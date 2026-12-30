#include "World/Actor/ServerActor.h"

#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Component/ActorLimitedLifetimeComponent.h"
#include "World/Actor/Component/BuoyancyComponent.h"
#include "World/Actor/Component/DeathTickingComponent.h"
#include "World/Actor/Component/DiscardFrictionFlagComponent.h"
#include "World/Actor/Component/ForceSendMotionPacketComponent.h"
#include "World/Actor/Component/HasAutoSteppedComponent.h"
#include "World/Actor/Component/HasTeleportedFlagComponent.h"
#include "World/Actor/Component/PersistentComponent.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/Molang.h"
#include "World/Actor/DynamicPropertyStore.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorMovementSystem.h"
#include "World/Actor/SunlightBurn.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/SpawnEggItem.h"
#include "Server/Profiler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Storage/FalconDataVersion.h"
#include "World/Actor/MobEffect.h"
#include "World/Level/Level.h"
#include "World/Level/LightSystem.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Network/ServerNetworkHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Core/Event/EventBus.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>

namespace {
    // squared blocks and degrees, pitch, yaw and head yaw together
    const float MOVE_SENT_FROM = 0.0001f;
    const float TURN_SENT_FROM = 4.0f;
    // squared blocks in a tick from which an actor counts as moving
    const float MOVING_FROM = 0.001f;
    // an actor at rest sends what is left of its way
    const float REST = 0.000001f;
    const float LEAST_DIFFERENCE = 0.00001f;
    const float FIRE_TICK_DAMAGE = 1.0f;
    // of the height
    const float BRIGHTNESS_LEVEL = 0.66f;

    const std::array<int32_t, 3> FLAG_WORD_IDS = {ActorFlags::FLAGS_DATA_ID, ActorFlags::FLAGS_2_DATA_ID,
                                                  ActorFlags::FLAGS_3_DATA_ID};

    // the angle a client gets: 256ths of a turn
    float sentAngle(float degrees) {
        return (float) (int8_t) (int) (degrees * 256.0f / 360.0f) * (360.0f / 256.0f);
    }

    std::array<int64_t, 3> flagWords(const ActorFlags &flags) {
        return {flags.getLowBits(), flags.getHighBits(), flags.getExtendedBits()};
    }
}

namespace {
    Tag floatList3(float x, float y, float z) {
        Tag list = Tag::ofList(Tag::Type::Float);
        list.addToList(Tag::ofFloat(x));
        list.addToList(Tag::ofFloat(y));
        list.addToList(Tag::ofFloat(z));
        return list;
    }

    float listValue(const Tag &data, const char *key, size_t index, float fallback) {
        const Tag *list = data.get(key);
        if (list == nullptr || !list->isList())
            return fallback;

        const std::vector<Tag> &values = list->getList();
        if (index >= values.size())
            return fallback;

        return values[index].asFloat();
    }

    const char *const HEALTH_ATTRIBUTE = "minecraft:health";

    Tag attributesTag(const ActorAttributes &attributes) {
        std::vector<Tag> list;
        for (const AttributeData &attribute: attributes.getAll()) {
            Tag entry = Tag::ofCompound();
            entry.putString("Name", attribute.mName);
            entry.putFloat("Base", attribute.mName == HEALTH_ATTRIBUTE ? attribute.mMaximum : attribute.mValue);
            entry.putFloat("Current", attribute.mValue);
            entry.putFloat("Min", attribute.mMinimum);
            entry.putFloat("Max", attribute.mMaximum);
            entry.putFloat("DefaultMin", attribute.mDefaultMinimum);
            entry.putFloat("DefaultMax", attribute.mDefaultMaximum);
            list.push_back(std::move(entry));
        }
        return Tag::ofList(Tag::Type::Compound, std::move(list));
    }
}

ServerActor::ServerActor(uint64_t runtimeId, const std::string &identifier)
        : Actor(runtimeId),
          mDefinitionIdentifier(&_entity().emplace<ActorDefinitionIdentifierComponent>(identifier)),
          mDirtyData(&_entity().emplace<ActorDataDirtyFlagsComponent>()),
          mPropertyComponent(&_entity().emplace<PropertyComponent>()),
          mDynamicPropertiesComponent(&_entity().emplace<DynamicPropertiesComponent>()) {
    // the natural spawner takes it back
    _entity().emplace<PersistentComponent>();
}

bool ServerActor::isPersistent() const {
    return _entity().all_of<PersistentComponent>() || !mNameTag.empty();
}

void ServerActor::setPersistent(bool persistent) {
    if (persistent)
        _entity().emplace_or_replace<PersistentComponent>();
    else
        _entity().remove<PersistentComponent>();
}

void ServerActor::setLimitedLife(int32_t ticks) {
    if (ticks >= 0)
        _entity().emplace_or_replace<ActorLimitedLifetimeComponent>(ticks);
    else
        _entity().remove<ActorLimitedLifetimeComponent>();
}

int32_t ServerActor::getLimitedLifeTicks() const {
    const auto *lifetime = _entity().try_get<ActorLimitedLifetimeComponent>();
    return lifetime != nullptr ? lifetime->mTicksLeft : -1;
}

bool ServerActor::tickLimitedLife() {
    auto *lifetime = _entity().try_get<ActorLimitedLifetimeComponent>();
    return lifetime != nullptr && lifetime->mTicksLeft > 0 && --lifetime->mTicksLeft == 0;
}

int32_t ServerActor::getDeathTicks() const {
    const auto *dying = _entity().try_get<DeathTickingComponent>();
    return dying != nullptr ? dying->mDeathTicks : 0;
}

void ServerActor::addDeathTick() {
    _entity().get_or_emplace<DeathTickingComponent>().mDeathTicks++;
}

void ServerActor::_copyComponentsTo(entt::handle destination) const {
    destination.emplace<ActorDefinitionIdentifierComponent>(*mDefinitionIdentifier);
    destination.emplace<ActorDataDirtyFlagsComponent>(*mDirtyData);
    destination.emplace<PropertyComponent>(*mPropertyComponent);
    destination.emplace<DynamicPropertiesComponent>(*mDynamicPropertiesComponent);
    if (mProjectile != nullptr)
        destination.emplace<ProjectileComponent>(*mProjectile);
    if (const auto *buoyancy = _entity().try_get<BuoyancyComponent>())
        destination.emplace<BuoyancyComponent>(*buoyancy);
    if (discardsFriction())
        destination.emplace<DiscardFrictionFlagComponent>();
    if (_entity().all_of<PersistentComponent>())
        destination.emplace<PersistentComponent>();
}

void ServerActor::_bindComponents() noexcept {
    mDefinitionIdentifier = &_entity().get<ActorDefinitionIdentifierComponent>();
    mDirtyData = &_entity().get<ActorDataDirtyFlagsComponent>();
    mPropertyComponent = &_entity().get<PropertyComponent>();
    mDynamicPropertiesComponent = &_entity().get<DynamicPropertiesComponent>();
    mProjectile = _entity().try_get<ProjectileComponent>();
}

void ServerActor::tick(ServerNetworkHandler &owner) {
    owner.getProfiler().beginSection(ProfilerSection::ActorEnvironment);
    tickFire(owner);
    SunlightBurn::tick(owner, *this);
    owner.getProfiler().endSection(ProfilerSection::ActorEnvironment);

    owner.getProfiler().beginSection(ProfilerSection::ActorPhysics);
    tickMovement(owner);
    owner.getProfiler().endSection(ProfilerSection::ActorPhysics);
}

void ServerActor::tickMovement(ServerNetworkHandler &owner) {
    ActorMovementSystem::tick(owner, *this);
}

PhysicsComponent ServerActor::getPhysics() const {
    PhysicsComponent physics;
    physics.mHasGravity = hasGravity();
    physics.mPushable = isPushable();
    return physics;
}

bool ServerActor::needsMovementSync() const {
    if (!mMovementSynced || _entity().all_of<ForceSendMotionPacketComponent>())
        return true;

    const Vector3f &position = getPosition();
    const float dx = position.x - mSyncedPosition.x;
    const float dy = position.y - mSyncedPosition.y;
    const float dz = position.z - mSyncedPosition.z;
    const float moved = dx * dx + dy * dy + dz * dz;
    if (moved > MOVE_SENT_FROM)
        return true;

    const Vector3f rotation = getRotation();
    const float turned = std::fabs(sentAngle(rotation.x) - sentAngle(mSyncedRotation.x))
                         + std::fabs(sentAngle(rotation.y) - sentAngle(mSyncedRotation.y))
                         + std::fabs(sentAngle(rotation.z) - sentAngle(mSyncedRotation.z));
    if (turned > TURN_SENT_FROM)
        return true;

    const Vector3f &motion = getMotion();
    return moved > REST && motion.x * motion.x + motion.y * motion.y + motion.z * motion.z < REST;
}

void ServerActor::markMovementSynced() {
    mSyncedPosition = getPosition();
    mSyncedRotation = getRotation();
    mMovementSynced = true;
    _entity().remove<HasTeleportedFlagComponent, HasAutoSteppedComponent, ForceSendMotionPacketComponent>();
}

float ServerActor::getBrightness(Level &level) const {
    const Vector3f position = getPosition();
    return LightSystem::brightnessAt(
            level, Vector3i((int32_t) std::floor(position.x),
                            (int32_t) std::floor(position.y + getSize().mHeight * BRIGHTNESS_LEVEL),
                            (int32_t) std::floor(position.z)));
}

bool ServerActor::hasTeleported() const {
    return _entity().all_of<HasTeleportedFlagComponent>();
}

bool ServerActor::hasAutoStepped() const {
    return _entity().all_of<HasAutoSteppedComponent>();
}

void ServerActor::markAutoStepped() {
    _entity().emplace_or_replace<HasAutoSteppedComponent>();
}

bool ServerActor::discardsFriction() const {
    return _entity().all_of<DiscardFrictionFlagComponent>();
}

void ServerActor::setDiscardsFriction(bool discards) {
    if (discards)
        _entity().emplace_or_replace<DiscardFrictionFlagComponent>();
    else
        _entity().remove<DiscardFrictionFlagComponent>();
}

double ServerActor::getBuoyancyTimer() const {
    const auto *buoyancy = _entity().try_get<BuoyancyComponent>();
    return buoyancy == nullptr ? 0.0 : buoyancy->mTimer;
}

void ServerActor::setBuoyancyTimer(double timer) {
    _entity().get_or_emplace<BuoyancyComponent>().mTimer = timer;
}

void ServerActor::updateMovingFlag() {
    const Vector3f &position = getPosition();
    const Vector3f &previous = getPreviousPosition();
    const float dx = position.x - previous.x;
    const float dy = position.y - previous.y;
    const float dz = position.z - previous.z;
    getFlags().set(ActorFlag::Moving, dx * dx + dy * dy + dz * dz > MOVING_FROM);
    keepPreviousPosition();
}

void ServerActor::takeChangedData(EntityDataMap &metadata) {
    const std::array<int64_t, 3> words = flagWords(getFlags());
    for (size_t index = 0; index < words.size(); ++index) {
        if (words[index] != mSyncedFlags[index])
            markDataDirty(FLAG_WORD_IDS[index]);
    }
    if (mDirtyData->mDirty.none())
        return;

    _appendDirtyData(metadata);
    mDirtyData->mDirty.reset();
    mSyncedFlags = words;
}

void ServerActor::markFlagsSynced() {
    mSyncedFlags = flagWords(getFlags());
}

void ServerActor::_appendDirtyData(EntityDataMap &metadata) const {
    const std::array<int64_t, 3> words = flagWords(getFlags());
    for (size_t index = 0; index < words.size(); ++index) {
        if (!_isDataDirty(FLAG_WORD_IDS[index]))
            continue;

        EntityDataEntry entry;
        entry.mId = FLAG_WORD_IDS[index];
        entry.mFormat = EntityDataFormat::Long;
        entry.mLongValue = words[index];
        metadata.mEntries.push_back(entry);
    }
}

void ServerActor::tickFire(ServerNetworkHandler &owner) {
    if (getFireTicks() <= 0)
        return;

    if (hasEffect(MobEffectId::FireResistance)) {
        setFireTicks(0);
        setOnFire(false);
        owner.syncActorFlags(*this);
        return;
    }

    if (getFireTicks() % 20 == 0)
        hurt(owner, FIRE_TICK_DAMAGE, ActorDamageSource::environment("death.attack.inFire", getName()));

    setFireTicks(getFireTicks() - 1);

    if (getFireTicks() <= 0) {
        setOnFire(false);
        owner.syncActorFlags(*this);
    }
}

bool ServerActor::hurt(ServerNetworkHandler &owner, float amount, Actor *attacker, int32_t lootingLevel) {
    ActorDamageSource source;
    source.mDeathMessageKey = attacker == nullptr    ? "death.attack.generic"
                              : attacker->isPlayer() ? "death.attack.player"
                                                     : "death.attack.mob";
    source.mAttacker = attacker;
    return hurt(owner, amount, source, lootingLevel);
}

bool ServerActor::hurt(ServerNetworkHandler &owner, float amount, const ActorDamageSource &damageSource,
                       int32_t lootingLevel) {
    Actor *attacker = damageSource.mAttacker;
    if (!isAlive() || amount < 0.0f || isInvulnerable()
        || ((isFireImmune() || hasEffect(MobEffectId::FireResistance)) && DamageCause::isFire(damageSource)))
        return false;

    // a mob struck for nothing still flinches and is pushed: other actors ignore it
    const bool living = dynamic_cast<MobActor *>(this) != nullptr;
    if (amount <= 0.0f && !living)
        return false;

    if (!senseDamage(owner, amount, damageSource))
        return onDamageRefused(owner, amount, damageSource);

    if (owner.getScriptEngine().beforeEntityHurt(*this, amount, damageSource) || amount < 0.0f
        || (amount <= 0.0f && !living))
        return false;

    int32_t immunityTicks = HIT_IMMUNITY_TICKS;
    HitKnockback knockback;
    if (!owner.allowHit(*this, damageSource, amount, immunityTicks, knockback) || (amount <= 0.0f && !living))
        return false;

    ServerPlayer *source = dynamic_cast<ServerPlayer *>(attacker);
    if (source != nullptr)
        source->recordAttacked(getRuntimeId(), owner.getCurrentTick());
    else if (auto *mobAttacker = dynamic_cast<MobActor *>(attacker); mobAttacker != nullptr && mobAttacker != this)
        mobAttacker->setLastHurtMob(getRuntimeId(), owner.getCurrentTick());

    const bool cooling = getNoDamageTicks() > 0 && !DamageCause::ignoresHurtTime(damageSource);

    // a worn minecraft:damage_absorption item takes what is left of the hit, all of it: the hit lands, health
    // and armor untouched
    const float remaining = cooling ? amount - getLastDamageAmount() : amount;
    if (remaining > 0.0f && absorbWithArmorSlot(owner, remaining, damageSource)) {
        setNoDamageTicks(immunityTicks);
        setLastDamageAmount(amount);
        owner.broadcastActorEvent(*this, EntityEventType::HurtAnimation);
        owner.knockBackFrom(*this, damageSource, amount, knockback);
        InfestedMobEffect::onHurt(owner, *this);
        return true;
    }

    const float rawAmount = amount;
    amount = absorbDamage(amount, damageSource);
    if (DamageCause::isReducedByResistance(damageSource))
        amount = resistDamage(amount);
    amount = adjustDamage(owner, amount, damageSource);

    // in the window after a hit only a stronger one lands, for the difference
    const float landedAmount = amount;
    if (cooling) {
        amount -= getLastDamageAmount();
        if (amount <= LEAST_DIFFERENCE) {
            InfestedMobEffect::onHurt(owner, *this);
            return false;
        }
    }

    onDamageLanding(owner, amount, damageSource);
    if (!isAlive() || onHurt(owner, amount, source))
        return true;

    reduceHealth(amount);
    setNoDamageTicks(immunityTicks);
    setLastDamageAmount(landedAmount);
    InfestedMobEffect::onHurt(owner, *this);
    if (auto *mob = dynamic_cast<MobActor *>(this))
        mob->setLastHurtSource(damageSource);
    onDamaged(owner, attacker);
    if (getHealth() > 0.0f)
        hurtArmor(owner, rawAmount, damageSource);
    owner.strikeThorns(*this, damageSource);

    // a burning mob's own hit, never its projectile: the projectile burns its target only by its own fire
    if (attacker != nullptr && !damageSource.mProjectile && getHealth() > 0.0f
        && catchFireFrom(*attacker, owner.getProperties().getDifficulty()))
        owner.syncActorFlags(*this);

    if (getHealth() > 0.0f)
        owner.syncActorAttributes(*this);

    owner.broadcastActorEvent(*this, EntityEventType::HurtAnimation);
    owner.getLevelFor(*this).postGameEvent(GameEvents::ENTITY_DAMAGE, getPosition(), this);
    owner.playLevelSound(owner.getLevelFor(*this), LevelSoundEvent::HIT, getPosition(), mDefinitionIdentifier->mIdentifier);
    owner.getScriptEngine().onEntityHurt(*this, amount, damageSource);

    // the push of the fatal hit too: the body flies
    if (living)
        owner.knockBackFrom(*this, damageSource, amount, knockback);

    if (getHealth() <= 0.0f) {
        int32_t looting = lootingLevel;
        if (looting < 0) {
            looting = source != nullptr ? ItemEnchantments::getLevel(source->getInventory().getItemInHand(),
                                                                     EnchantmentIds::LOOTING)
                                        : 0;
        }
        mFatalSource = &damageSource;
        kill(owner, source, looting);
        mFatalSource = nullptr;
    }

    return true;
}

void ServerActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    // a pack projectile has no class of its own: without its flags the client never shows its name
    const json::Value *definition = mDefinition == nullptr ? nullptr : EntityDefinitions::find(getTypeId());
    const json::Value *components = definition == nullptr ? nullptr : definition->get("components");
    const json::Value *nameable = components == nullptr ? nullptr : components->get("minecraft:nameable");
    if (nameable == nullptr)
        return;

    EntityDataEntry flags;
    flags.mId = ActorFlags::FLAGS_DATA_ID;
    flags.mFormat = EntityDataFormat::Long;
    flags.mLongValue = getFlags().getLowBits();
    metadata.mEntries.push_back(flags);

    const json::Value *shown = nameable->get("always_show");
    EntityDataEntry alwaysShow;
    alwaysShow.mId = ActorFlags::ALWAYS_SHOW_NAME_TAG_DATA_ID;
    alwaysShow.mFormat = EntityDataFormat::Byte;
    alwaysShow.mByteValue = shown != nullptr && shown->boolean(false) ? 1 : 0;
    metadata.mEntries.push_back(alwaysShow);
}

std::string ServerActor::getPickItem() const {
    return SpawnEggItem::eggOf(getIdentifier());
}

void ServerActor::kill(ServerNetworkHandler &owner, ServerPlayer *source, int32_t lootingLevel) {
    (void) lootingLevel;

    if (isDead())
        return;

    setHealth(0.0f);
    owner.syncActorAttributes(*this);
    owner.broadcastActorEvent(*this, getDeathEvent());
    setDead(true);
    MobEffectDeathEffects(*this).apply(owner, *this);
    if (!isKnockedBackOnDeath())
        setMotion(Vector3f(0.0f, 0.0f, 0.0f));

    EventSignal<ActorDeathBeforeEvent> &death = owner.getEventBus().before().mActorDeath;
    if (death.hasSubscribers()) {
        ActorDeathBeforeEvent event(*this, source, mDeathDropsHeld ? &mDeathDrops : nullptr,
                                    mDeathDropsHeld ? &mDeathExperience : nullptr);
        if (mFatalSource != nullptr)
            event.mAttacker = mFatalSource->mAttacker;
        death.emit(event);
    }

    if (mDeathDropsHeld) {
        mDeathDropsHeld = false;
        Level &level = owner.getLevelFor(*this);
        const Vector3f position = getPosition();
        for (const ItemStack &drop: mDeathDrops)
            owner.dropItem(level, position, drop, ItemActorHandler::randomDropMotion(),
                           ItemActorHandler::DROP_PICKUP_DELAY, this);
        owner.spawnExperienceOrbs(level, position, mDeathExperience);
        mDeathDrops.clear();
        mDeathExperience = 0;
    }

    if (mFatalSource != nullptr) {
        owner.getScriptEngine().onEntityDie(*this, *mFatalSource);
        return;
    }
    ActorDamageSource fallback;
    fallback.mDeathMessageKey = "death.attack.generic";
    fallback.mAttacker = source;
    owner.getScriptEngine().onEntityDie(*this, fallback);
}

bool ServerActor::isProjectile() const {
    return hasKind<ProjectileFlagComponent>();
}

void ServerActor::setProjectile(bool value) {
    if (value)
        _addKind<ProjectileFlagComponent>();
    else
        _entity().remove<ProjectileFlagComponent>();
}

ProjectileComponent &ServerActor::_projectileComponent() const {
    if (mProjectile == nullptr)
        mProjectile = &_entity().emplace<ProjectileComponent>();
    return *mProjectile;
}

ProjectileComponent &ServerActor::_projectileConfig() const {
    ProjectileComponent &projectile = _projectileComponent();
    if (!projectile.mSettingsRead) {
        ProjectileComponent settings;
        if (!ProjectileComponent::find(mDefinitionIdentifier->mIdentifier, mDefinition, settings))
            settings = _undefinedProjectileComponent();
        projectile.setSettings(settings);
    }
    return projectile;
}

ProjectileData &ServerActor::getProjectileData() {
    return _projectileComponent().mData;
}

const ProjectileData &ServerActor::getProjectileData() const {
    return _projectileComponent().mData;
}

void ServerActor::setPiercing(int32_t level) {
    if (level <= 0)
        return;
    ProjectileComponent &projectile = getProjectileComponent();
    projectile.mData.mPiercingLevel = level;
    projectile.mData.mHitsLeft = level + 1;
    projectile.mMultipleTargets = true;
}

const ProjectileComponent &ServerActor::getProjectileComponent() const {
    return _projectileConfig();
}

ProjectileComponent &ServerActor::getProjectileComponent() {
    return _projectileConfig();
}

const std::vector<ActorPropertyDescription> *ServerActor::getPropertySchema() const {
    if (mDefinition != nullptr)
        return &mDefinition->mProperties;
    return EntityDefinitions::findProperties(mDefinitionIdentifier->mIdentifier);
}

const ActorPropertyDescription *ServerActor::findPropertyDescription(const std::string &name) const {
    const std::vector<ActorPropertyDescription> *schema = getPropertySchema();
    return schema == nullptr ? nullptr : ActorPropertySchema::find(*schema, name);
}

void ServerActor::initializeProperties() {
    const std::vector<ActorPropertyDescription> *schema = getPropertySchema();
    if (schema == nullptr)
        return;

    for (const ActorPropertyDescription &descriptor: *schema) {
        const bool computed = !descriptor.mDefaultExpression.empty();
        if (descriptor.mType == ActorPropertyDescription::Type::Float) {
            if (!hasFloatProperty(descriptor.mName))
                setFloatProperty(descriptor.mName,
                                 computed ? (float) Molang::evaluate(descriptor.mDefaultExpression, *this).mNumber
                                          : descriptor.mDefaultFloat);
            continue;
        }

        if (hasIntProperty(descriptor.mName))
            continue;

        int32_t value = descriptor.mDefaultInt;
        if (computed) {
            const MolangValue result = Molang::evaluate(descriptor.mDefaultExpression, *this);
            value = descriptor.mType == ActorPropertyDescription::Type::Bool ? (result.isTrue() ? 1 : 0)
                                                                             : (int32_t) std::lround(result.mNumber);
        }
        setIntProperty(descriptor.mName, value);
    }
}

Tag ServerActor::saveNbt() const {
    Tag data = Tag::ofCompound();

    data.putString("identifier", mDefinitionIdentifier->mIdentifier);
    data.putLong("UniqueID", getUniqueId());
    data.putLong(FalconDataVersion::TAG, FalconDataVersion::CURRENT);
    const Vector3f &position = getPosition();
    data.put("Pos", floatList3(position.x, position.y, position.z));
    const Vector3f angles = getRotation();
    Tag rotation = Tag::ofList(Tag::Type::Float);
    rotation.addToList(Tag::ofFloat(angles.y));
    rotation.addToList(Tag::ofFloat(angles.x));
    data.put("Rotation", rotation);
    const Vector3f &motion = getMotion();
    data.put("Motion", floatList3(motion.x, motion.y, motion.z));

    data.put("Attributes", attributesTag(getAttributes()));
    if (!mNameTag.empty())
        data.putString("CustomName", mNameTag);
    data.putByte("Persistent", _entity().all_of<PersistentComponent>() ? 1 : 0);
    // the game's key for any actor's owner: a mob saved after this writes its tamer over it
    data.putLong("OwnerNew", getOwnerUniqueId());
    saveTags(data);

    // the riders still to come back keep their seat: a player who left, a mob whose chunk is not loaded
    std::vector<int64_t> passengers = getPassengers();
    passengers.insert(passengers.end(), mPendingPassengers.begin(), mPendingPassengers.end());
    if (!passengers.empty()) {
        std::vector<Tag> links;
        for (size_t index = 0; index < passengers.size(); ++index) {
            Tag link = Tag::ofCompound();
            link.putLong("entityID", passengers[index]);
            link.putInt("linkID", (int32_t) index);
            links.push_back(std::move(link));
        }
        data.put("LinksTag", Tag::ofList(Tag::Type::Compound, std::move(links)));
    }

    if (const auto *schema = getPropertySchema()) {
        Tag properties = mPropertyComponent->mValues.toNbt(*schema);
        if (!properties.getKeys().empty())
            data.put("properties", std::move(properties));
    }

    data.put("DynamicProperties", serializeDynamicProperties(mDynamicPropertiesComponent->mValues));

    return data;
}

void ServerActor::loadNbt(const Tag &data) {
    if (!data.isCompound())
        return;

    if (data.contains("UniqueID"))
        setUniqueId(data.getLong("UniqueID"));

    const Vector3f position = getPosition();
    setPosition(Vector3f(listValue(data, "Pos", 0, position.x), listValue(data, "Pos", 1, position.y),
                         listValue(data, "Pos", 2, position.z)));

    if (data.contains(FalconDataVersion::TAG) && !data.contains("Attributes")) {
        setRotation(Vector3f(listValue(data, "Rotation", 0, 0.0f), listValue(data, "Rotation", 1, 0.0f),
                             listValue(data, "Rotation", 2, 0.0f)));
    } else {
        const float yaw = listValue(data, "Rotation", 0, 0.0f);
        setRotation(Vector3f(listValue(data, "Rotation", 1, 0.0f), yaw, yaw));
    }

    setMotion(Vector3f(listValue(data, "Motion", 0, 0.0f), listValue(data, "Motion", 1, 0.0f),
                       listValue(data, "Motion", 2, 0.0f)));

    const Tag *attributes = data.get("Attributes");
    if (attributes != nullptr && attributes->isList()) {
        for (const Tag &attribute: attributes->getList()) {
            if (!attribute.isCompound())
                continue;

            const std::string name = attribute.getString("Name", std::string());
            if (name == HEALTH_ATTRIBUTE) {
                setMaxHealth(attribute.getFloat("Max", getMaxHealth()));
                setHealth(attribute.getFloat("Current", getHealth()));
            } else if (!name.empty()) {
                getAttributes().setClamped(name, attribute.getFloat("Current", getAttributes().get(name)));
            }
        }
    } else {
        setMaxHealth(data.getFloat("MaxHealth", getMaxHealth()));
        setHealth(data.getFloat("Health", getHealth()));
    }

    mNameTag = data.getString("CustomName", data.getString("NameTag", mNameTag));
    setPersistent(data.getByte("Persistent", 1) != 0);
    setOwnerUniqueId(data.getLong("OwnerNew", getOwnerUniqueId()));

    loadTags(data);

    mPendingPassengers.clear();
    const Tag *links = data.get("LinksTag");
    if (links != nullptr && links->isList()) {
        for (const Tag &link: links->getList()) {
            if (link.isCompound() && link.contains("entityID"))
                mPendingPassengers.push_back(link.getLong("entityID"));
        }
    }

    const Tag *properties = data.get("properties");
    if (const auto *schema = getPropertySchema(); properties != nullptr && properties->isCompound() && schema != nullptr)
        mPropertyComponent->mValues.loadNbt(*properties, *schema);

    const Tag *intProperties = data.get("IntProperties");
    if (intProperties != nullptr && intProperties->isCompound()) {
        for (const std::string &name: intProperties->getKeys())
            setIntProperty(name, intProperties->getInt(name, 0));
    }

    const Tag *floatProperties = data.get("FloatProperties");
    if (floatProperties != nullptr && floatProperties->isCompound()) {
        for (const std::string &name: floatProperties->getKeys())
            setFloatProperty(name, floatProperties->getFloat(name, 0.0f));
    }

    const Tag *dynamicProperties = data.get("DynamicProperties");
    if (dynamicProperties != nullptr)
        deserializeDynamicProperties(*dynamicProperties, mDynamicPropertiesComponent->mValues);
}
