#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Player/FogStack.h"
#include "World/Actor/Player/PlayerInventoryComponent.h"
#include "World/Actor/Component/BrushEffectsCooldownComponent.h"
#include "World/Actor/Component/ControlSchemeComponent.h"
#include "World/Actor/Component/DepenetrationComponent.h"
#include "World/Actor/Component/ElytraFlightTimeTicksComponent.h"
#include "World/Actor/Component/FallFlyTicksComponent.h"
#include "World/Actor/Component/GainedRaidOmenAtPositionComponent.h"
#include "World/Actor/Component/JumpRidingScaleComponent.h"
#include "World/Actor/Component/MovementEffectsComponent.h"
#include "World/Actor/Component/PlayerFlagComponents.h"
#include "World/Actor/Component/ScanForDolphinTimerComponent.h"
#include "World/Actor/Component/TimerComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "Network/ConnectionRequest.h"
#include "World/Actor/Movement/MovementConstants.h"

#include "World/Actor/DynamicPropertyStore.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/Definition/DefinitionTimer.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/Misc/ArmorStandActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Neutral/PufferfishActor.h"
#include "World/Actor/Player/ArmorProtection.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Level/Block/Inventory/EnderChestInventoryStore.h"
#include "Core/Math/MathConstants.h"
#include "Core/Event/EventBus.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemDurability.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Storage/FalconDataVersion.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/CameraInstructionPacket.h"
#include "Protocol/Packets/ClientboundControlSchemeSetPacket.h"
#include "Protocol/Packets/SetHudPacket.h"
#include "Protocol/Packets/UpdateClientInputLocksPacket.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/PlayerStartItemCooldownPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/MovementEffectPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Server/CameraPresetRegistry.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Scripting/Binding/ScriptRaycast.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Server/Localization.h"
#include "Server/Translatable.h"
#include "World/Item/ItemProperties.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>

namespace {
    constexpr const char *PLAYER_IDENTIFIER = "minecraft:player";
    constexpr float VANILLA_UNARMED_DAMAGE = 1.0f;

    // the vanilla table already counts the vanilla empty hand; minecraft:damage adds to it
    float weaponBaseDamage(float unarmed, const ItemStack &weapon, const ItemData *data) {
        if (data != nullptr && data->mAttackDamage > 0)
            return unarmed + (float) data->mAttackDamage - VANILLA_UNARMED_DAMAGE;
        const CustomItemDefinition *custom = weapon.isAir() || weapon.mDefinition == nullptr
                                                     ? nullptr
                                                     : CustomContentRegistry::getInstance().findItem(
                                                               weapon.mDefinition->getIdentifier());
        return custom == nullptr ? unarmed : unarmed + (float) custom->mDamage;
    }

    const char *TAG_POS = "Pos";
    const char *TAG_MOTION = "Motion";
    const char *TAG_ROTATION = "Rotation";
    const char *TAG_HEALTH = "Health";
    const char *TAG_FIRE = "Fire";
    const char *TAG_AIR = "Air";
    const char *TAG_GAME_MODE = "playerGameType";
    const char *TAG_TIME_SINCE_REST = "TimeSinceRest";
    const char *TAG_FIRST_PLAYED = "firstPlayed";
    const char *TAG_LAST_PLAYED = "lastPlayed";
    const char *TAG_LAST_KNOWN_XUID = "LastKnownXUID";
    const char *TAG_NAME = "NameTag";
    const char *TAG_INVENTORY = "Inventory";
    const char *TAG_OFF_INVENTORY = "OffInventory";
    const char *TAG_ENDER_ITEMS = "EnderItems";
    const char *TAG_SELECTED_SLOT = "SelectedInventorySlot";
    const char *TAG_FOOD_LEVEL = "foodLevel";
    const char *TAG_FOOD_EXHAUSTION_LEVEL = "foodExhaustionLevel";
    const char *TAG_FOOD_SATURATION_LEVEL = "foodSaturationLevel";
    const char *TAG_FOOD_TICK_TIMER = "foodTickTimer";
    const char *TAG_XP_LEVEL = "XpLevel";
    const char *TAG_XP_PROGRESS = "XpP";
    const char *TAG_LIFETIME_XP_TOTAL = "XpTotal";
    const char *TAG_ACTIVE_EFFECTS = "ActiveEffects";
    const char *TAG_SPAWN_X = "SpawnX";
    const char *TAG_SPAWN_Y = "SpawnY";
    const char *TAG_SPAWN_Z = "SpawnZ";
    const char *TAG_SPAWN_LEVEL = "SpawnLevel";
    const char *TAG_SPAWN_BLOCK_X = "SpawnBlockPositionX";
    const char *TAG_SPAWN_BLOCK_Y = "SpawnBlockPositionY";
    const char *TAG_SPAWN_BLOCK_Z = "SpawnBlockPositionZ";
    const char *TAG_SPAWN_DIMENSION = "SpawnDimension";
    const int32_t UNSET_SPAWN_DIMENSION = 3;
    const int32_t UNSET_SPAWN_COORDINATE = std::numeric_limits<int32_t>::min();

    int64_t currentTimeMillis() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }

    Tag floatList(float first, float second, float third) {
        return Tag::ofList(Tag::Type::Float, {Tag::ofFloat(first), Tag::ofFloat(second), Tag::ofFloat(third)});
    }

    float listValue(const Tag &data, const char *key, size_t index, float fallback) {
        const Tag *list = data.get(key);
        if (list == nullptr || list->getType() != Tag::Type::List)
            return fallback;

        const std::vector<Tag> &values = list->getList();
        if (index >= values.size())
            return fallback;

        return values[index].asFloat();
    }

    constexpr float MAX_REACH = 8.0f;
    constexpr float FACING_MIN_DISTANCE = 1.0e-4f;

    template <typename Flag>
    void setFlag(entt::handle entity, bool value) {
        if (value)
            entity.emplace_or_replace<Flag>();
        else
            entity.remove<Flag>();
    }

    template <typename... Flags>
    void copyFlags(entt::handle source, entt::handle destination) {
        ((source.all_of<Flags>() ? (void) destination.emplace<Flags>() : (void) 0), ...);
    }

    template <typename Component>
    void copyOptional(entt::handle source, entt::handle destination) {
        if (const auto *component = source.try_get<Component>())
            destination.emplace<Component>(*component);
    }

    constexpr float SPIN_ATTACK_REACH = 1.0f;
    constexpr float SPIN_ATTACK_BOUNCE = -0.2f;
    // the spin ends on the twentieth tick, or from the sixth once on the ground
    constexpr int32_t SPIN_ATTACK_LAST_TICK = 19;
    constexpr int32_t SPIN_ATTACK_LANDING_TICK = 5;
    constexpr float KNOCKBACK_PER_ENCHANTMENT_LEVEL = 1.15f;

    void broadcastEvent(ServerNetworkHandler &owner, const Actor &actor, EntityEventType eventType) {
        ActorEventPacket packet;
        packet.mRuntimeActorId = actor.getRuntimeId();
        packet.mEventId = (uint8_t) eventType;
        packet.mEventData = 0;
        packet.mHasFirePosition = false;

        owner.sendToActorViewers(actor, packet, true);
    }

    // the client shows as many particles as the packet says: none for 0
    const float HIT_PARTICLES = 55.0f;

    void broadcastAnimation(ServerNetworkHandler &owner, const Actor &actor, AnimatePacket::Action action) {
        AnimatePacket packet;
        packet.mAction = action;
        packet.mRuntimeActorId = actor.getRuntimeId();
        packet.mData = HIT_PARTICLES;
        packet.mSwingSource.clear();

        owner.sendToActorViewers(actor, packet, true);
    }

    ActorDamageSource meleeSourceOf(ServerPlayer &attacker, const Actor &victim, const Item *weapon) {
        const char *cause = weapon == nullptr ? nullptr : weapon->getAttackCause(attacker);
        ActorDamageSource source = ActorDamageSource::attack(
                cause == nullptr ? "death.attack.player" : DamageCause::findDeathMessageKey(cause), victim.getName(),
                attacker, attacker.getName(), attacker.getPosition());
        if (cause != nullptr)
            source.withCause(cause);
        return source;
    }

    // sprinting pushes as one level of the enchantment would
    float knockbackLevelOf(const ServerPlayer &attacker, const ItemStack &weapon) {
        return KNOCKBACK_PER_ENCHANTMENT_LEVEL * (float) ItemEnchantments::getLevel(weapon, EnchantmentIds::KNOCKBACK)
               + (attacker.getFlags().get(ActorFlag::Sprinting) ? 1.0f : 0.0f);
    }
}

void ServerPlayer::wearArmor(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
    if (!DamageCause::isReducedByArmor(source))
        return;

    bool changed = false;
    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot) {
        ItemStack armor = getInventory().getArmor(slot);
        if (!ArmorProtection::isWornBy(armor, source))
            continue;

        const bool head = slot == PlayerInventory::ARMOR_HEAD && DamageCause::fallsOnHead(source);
        const int wear = ArmorProtection::wearOf(amount) + (head ? ArmorProtection::helmetWearOf(amount) : 0);
        if (!ItemDurability::apply(this, armor, wear))
            continue;

        if (armor.isAir())
            owner.playLevelSound(owner.getLevelFor(*this), LevelSoundEvent::BREAK, getPosition(), "minecraft:player");
        getInventory().setArmor(slot, std::move(armor));
        changed = true;
    }

    if (changed) {
        getInventoryManager().syncContents(InventoryManager::InventoryId::Armor);
        InventoryHandler::sendArmorContent(owner, *this);
    }
}

bool ServerPlayer::canStandOnPowderSnow() const {
    const ItemStack &boots = getInventory().getArmor(PlayerInventory::ARMOR_FEET);
    return !boots.isAir() && boots.mDefinition->getIdentifier() == MovementPhysics::LEATHER_BOOTS;
}

DepenetrationComponent &ServerPlayer::getCollisionRecovery() {
    return _entity().get_or_emplace<DepenetrationComponent>();
}

JumpRidingScaleComponent &ServerPlayer::getJumpRidingScale() {
    return _entity().get_or_emplace<JumpRidingScaleComponent>();
}

float ServerPlayer::getBodyHeight() const {
    return hasScaleOverride() ? getPoseHeight() : MovementPhysics::PLAYER_HEIGHT;
}

float ServerPlayer::getPoseHeight() const {
    const ActorFlags &flags = getFlags();
    if (flags.get(ActorFlag::Swimming) || flags.get(ActorFlag::Gliding) || flags.get(ActorFlag::Crawling))
        return MovementPhysics::PLAYER_CRAWLING_HEIGHT * getScale();
    if (flags.get(ActorFlag::Sneaking))
        return MovementPhysics::PLAYER_SNEAKING_HEIGHT * getScale();
    return MovementPhysics::PLAYER_HEIGHT * getScale();
}

float ServerPlayer::getArmorKnockbackResistance() const {
    float resistance = 0.0f;
    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot)
        resistance += ItemProperties::getArmorKnockbackResistance(getInventory().getArmor(slot));
    return resistance;
}

int ServerPlayer::getArmorFireProtection() const {
    int levels = 0;
    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot)
        levels += ItemEnchantments::getLevel(getInventory().getArmor(slot), EnchantmentIds::FIRE_PROTECTION);
    return levels;
}

void ServerPlayer::initializeAttributes() {
    getAttributes() = ActorAttributes::createPlayerDefaults();
    mDefinition.applyAttributes(getAttributes());
    _followDefinitionScale();
}

void ServerPlayer::_followDefinitionScale() {
    const float scale = mDefinition.getScale();
    if (scale == mDefinitionScale)
        return;

    mDefinitionScale = scale;
    setScale(scale);
}

void ServerPlayer::addComponentGroup(const std::string &group) {
    if (mDefinition.addComponentGroup(group) != nullptr)
        *mExhaustionCosts = mDefinition.getExhaustionCosts();
}

void ServerPlayer::removeComponentGroup(const std::string &group) {
    const json::Value *removed = mDefinition.removeComponentGroup(group);
    if (removed == nullptr)
        return;

    *mExhaustionCosts = mDefinition.getExhaustionCosts();
    if (removed->get("minecraft:timer") != nullptr)
        DefinitionTimer::restart(_entity());
}

bool ServerPlayer::giveComponent(const std::string &name, const std::string &text) {
    if (!mDefinition.giveComponent(name, text))
        return false;
    *mExhaustionCosts = mDefinition.getExhaustionCosts();
    return true;
}

bool ServerPlayer::takeComponentBack(const std::string &name) {
    const json::Value *removed = mDefinition.takeComponentBack(name);
    if (removed == nullptr)
        return false;

    *mExhaustionCosts = mDefinition.getExhaustionCosts();
    if (removed->get("minecraft:timer") != nullptr)
        DefinitionTimer::restart(_entity());
    return true;
}

void ServerPlayer::tickDefinition(ServerNetworkHandler &owner) {
    if (!isSpawned() || isDead())
        return;

    if (!mDefinitionStarted) {
        mDefinitionStarted = true;
        EntityEvents::fire(owner, *this, "minecraft:entity_spawned");
    }
    if (const auto *sensor = mDefinition.getFields<EntityDefinitions::EnvironmentSensor>(
                EntityDefinitions::ComponentId::EnvironmentSensor))
        EntityEvents::fireSensor(owner, *this, *sensor);

    // once a tick, as the game does: a group an event swaps for another never shows between the two
    if (mDefinition.takeGroupsChanged()) {
        mDefinition.applyAddedAttributes(getAttributes());
        _followDefinitionScale();
        // sends the attributes and the entity data, the variants included, on the next tick
        getEffects().refreshDerivedAttributes();
    }
    mDefinition.tickSpellEffects(owner, *this);
    DefinitionTimer::tick(owner, *this, _entity(), mDefinition.findComponent(EntityDefinitions::ComponentId::Timer));
}

const std::vector<ActorPropertyDescription> *ServerPlayer::getPropertySchema() {
    static const std::string IDENTIFIER = PLAYER_IDENTIFIER;
    const CustomActorDefinition *definition = CustomContentRegistry::getInstance().getActorDefinition(IDENTIFIER);
    if (definition != nullptr)
        return &definition->mProperties;
    return EntityDefinitions::findProperties(IDENTIFIER);
}

EntityProperties ServerPlayer::getNetworkProperties() const {
    const std::vector<ActorPropertyDescription> *schema = getPropertySchema();
    return schema == nullptr ? EntityProperties() : mPropertyComponent->mValues.toNetwork(*schema);
}

void ServerPlayer::_copyComponentsTo(entt::handle destination) const {
    const entt::handle source = _entity();
    destination.emplace<PlayerInventoryComponent>(source.get<PlayerInventoryComponent>());
    destination.emplace<BreathableComponent>(*mBreathable);
    destination.emplace<PropertyComponent>(*mPropertyComponent);
    destination.emplace<DynamicPropertiesComponent>(*mDynamicPropertiesComponent);
    destination.emplace<UserEntityIdentifierComponent>(*mIdentity);
    destination.emplace<ActorGameTypeComponent>(*mGameType);
    destination.emplace<AbilitiesComponent>(*mAbilities);
    destination.emplace<ExhaustionComponent>(*mExhaustionCosts);
    destination.emplace<ItemInUseComponent>(*mItemInUse);
    destination.emplace<ActorItemCooldownsComponent>(*mCooldowns);
    destination.emplace<InsomniaComponent>(*mInsomnia);
    destination.emplace<SleepCounterComponent>(*mSleepCounter);
    destination.emplace<FogCommandComponent>(*mFog);
    destination.emplace<UnlockedRecipesServerComponent>(*mUnlockedRecipes);
    destination.emplace<WardenSpawnTrackerComponent>(*mWardenTracker);
    destination.emplace<ClientInputLockComponent>(*mInputLock);
    destination.emplace<SwimAmountComponent>(*mSwimAmount);
    destination.emplace<SneakingComponent>(*mSneaking);
    destination.emplace<MovementEffectsComponent>(source.get<MovementEffectsComponent>());
    destination.emplace<ScanForDolphinTimerComponent>(source.get<ScanForDolphinTimerComponent>());
    destination.emplace<FallFlyTicksComponent>(source.get<FallFlyTicksComponent>());
    destination.emplace<ControlSchemeComponent>(source.get<ControlSchemeComponent>());
    copyOptional<ElytraFlightTimeTicksComponent>(source, destination);
    copyOptional<BrushEffectsCooldownComponent>(source, destination);
    copyOptional<GainedRaidOmenAtPositionComponent>(source, destination);
    copyOptional<TimerComponent>(source, destination);
    copyFlags<IsShowingCreditsFlagComponent, PlayerIsSleepingFlagComponent, ServerPlayerTeleportingFlagComponent,
              ControlSchemeSetByCommandComponent>(source, destination);
}

void ServerPlayer::_bindComponents() noexcept {
    const entt::handle entity = _entity();
    mBreathable = &entity.get<BreathableComponent>();
    mPropertyComponent = &entity.get<PropertyComponent>();
    mDynamicPropertiesComponent = &entity.get<DynamicPropertiesComponent>();
    mIdentity = &entity.get<UserEntityIdentifierComponent>();
    mGameType = &entity.get<ActorGameTypeComponent>();
    mAbilities = &entity.get<AbilitiesComponent>();
    mExhaustionCosts = &entity.get<ExhaustionComponent>();
    mItemInUse = &entity.get<ItemInUseComponent>();
    mCooldowns = &entity.get<ActorItemCooldownsComponent>();
    mInsomnia = &entity.get<InsomniaComponent>();
    mSleepCounter = &entity.get<SleepCounterComponent>();
    mFog = &entity.get<FogCommandComponent>();
    mUnlockedRecipes = &entity.get<UnlockedRecipesServerComponent>();
    mWardenTracker = &entity.get<WardenSpawnTrackerComponent>();
    mInputLock = &entity.get<ClientInputLockComponent>();
    mSwimAmount = &entity.get<SwimAmountComponent>();
    mSneaking = &entity.get<SneakingComponent>();
}

ServerPlayer::ServerPlayer(const NetworkIdentifier &id, uint64_t runtimeId, PacketSender *sender)
        : Actor(runtimeId), mId(id), mLoginState(LoginState::Connecting),
          mInventory(*_entity().emplace<PlayerInventoryComponent>(std::make_shared<PlayerInventory>()).mInventory),
          mSender(sender) {
    _addKind<PlayerComponent>();
    const entt::handle entity = _entity();
    entity.emplace<BreathableComponent>(MAX_AIR_SUPPLY);
    entity.emplace<PropertyComponent>();
    entity.emplace<DynamicPropertiesComponent>();
    entity.emplace<UserEntityIdentifierComponent>();
    entity.emplace<ActorGameTypeComponent>();
    entity.emplace<AbilitiesComponent>();
    entity.emplace<ExhaustionComponent>(mDefinition.getExhaustionCosts());
    entity.emplace<ItemInUseComponent>();
    entity.emplace<ActorItemCooldownsComponent>();
    entity.emplace<InsomniaComponent>();
    entity.emplace<SleepCounterComponent>();
    entity.emplace<FogCommandComponent>();
    entity.emplace<UnlockedRecipesServerComponent>();
    entity.emplace<WardenSpawnTrackerComponent>();
    entity.emplace<ClientInputLockComponent>();
    entity.emplace<SwimAmountComponent>();
    entity.emplace<SneakingComponent>();
    entity.emplace<MovementEffectsComponent>();
    entity.emplace<ScanForDolphinTimerComponent>();
    entity.emplace<FallFlyTicksComponent>();
    entity.emplace<ControlSchemeComponent>();
    ServerPlayer::_bindComponents();
    _updatePortalTimers();
    getEffects().setEventCallback([this](const MobEffectInstance &effect, MobEffectEvent event) {
        if (mSender == nullptr || !mEffectsNetworkReady)
            return;

        MobEffectPacket packet;
        packet.mRuntimeActorId = getRuntimeId();
        packet.mEvent = event == MobEffectEvent::Add      ? MobEffectPacket::Event::Add
                        : event == MobEffectEvent::Modify ? MobEffectPacket::Event::Modify
                                                          : MobEffectPacket::Event::Remove;
        packet.mEffectId = (int32_t) effect.mId;
        packet.mAmplifier = event == MobEffectEvent::Remove ? 0 : effect.mAmplifier;
        packet.mParticles = event == MobEffectEvent::Remove ? false : effect.mParticles;
        packet.mDuration = event == MobEffectEvent::Remove ? 0 : effect.mDuration;
        packet.mTick = 0;
        packet.mAmbient = event == MobEffectEvent::Remove ? false : effect.mAmbient;
        mSender->sendPacketTo(mId, packet);
        awaitMovementChange();
    });
}

bool ServerPlayer::isWatchingEndCredits() const {
    return _entity().all_of<IsShowingCreditsFlagComponent>();
}

void ServerPlayer::setWatchingEndCredits(bool watching) {
    setFlag<IsShowingCreditsFlagComponent>(_entity(), watching);
}

bool ServerPlayer::isSleeping() const {
    return _entity().all_of<PlayerIsSleepingFlagComponent>();
}

void ServerPlayer::setSleeping(const Vector3i &position) {
    setFlag<PlayerIsSleepingFlagComponent>(_entity(), true);
    mSleepingPosition = position;
}

void ServerPlayer::clearSleeping() {
    setFlag<PlayerIsSleepingFlagComponent>(_entity(), false);
}

void ServerPlayer::gainRaidOmenAt(const Vector3i &position) {
    const entt::handle entity = _entity();
    if (!entity.all_of<GainedRaidOmenAtPositionComponent>())
        entity.emplace<GainedRaidOmenAtPositionComponent>(position);
}

std::optional<Vector3i> ServerPlayer::takeRaidOmenPosition() {
    const entt::handle entity = _entity();
    const auto *gained = entity.try_get<GainedRaidOmenAtPositionComponent>();
    if (gained == nullptr)
        return std::nullopt;

    const Vector3i position = gained->mPosition;
    entity.remove<GainedRaidOmenAtPositionComponent>();
    return position;
}

BrushEffectsCooldownComponent &ServerPlayer::getBrushCooldown() {
    return _entity().get_or_emplace<BrushEffectsCooldownComponent>();
}

void ServerPlayer::_setAwaitingTeleport(bool awaiting) {
    setFlag<ServerPlayerTeleportingFlagComponent>(_entity(), awaiting);
}

bool ServerPlayer::isAwaitingTeleport() const {
    return _entity().all_of<ServerPlayerTeleportingFlagComponent>()
           && std::chrono::steady_clock::now() - mLastTeleport < POST_TELEPORT_GRACE;
}

std::string ServerPlayer::localize(const std::string &key, const std::vector<std::string> &parameters) const {
    return Localization::getInstance().translate(mLocale, key, parameters);
}

float ServerPlayer::_applyAttackerModifiers(float damage) const {
    damage = applyAttackEffects(damage);
    if (_isCriticalHit())
        damage += damage * 0.5f;

    return damage;
}

bool ServerPlayer::_isCriticalHit() const {
    return !isFlying() && !isOnGround() && getFallDistance() > 0.0f && !hasEffect(MobEffectId::Blindness)
           && !getFlags().get(ActorFlag::Swimming) && !getFlags().get(ActorFlag::Riding)
           && !getFlags().get(ActorFlag::Gliding);
}

Vector3f ServerPlayer::getLookDirection() const {
    const float pitch = getRotation().x * MathConstants::DEGREES_TO_RADIANS_F;
    const float yaw = getRotation().y * MathConstants::DEGREES_TO_RADIANS_F;
    return Vector3f(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
}

bool ServerPlayer::_isFacing(ServerNetworkHandler &owner, const Vector3f &targetFeet, float width, float height) const {
    const float threshold = std::clamp(owner.getProperties().getPlayerMovementActionDirectionThreshold(), 0.0f, 1.0f);
    const Vector3f eye(getPosition().x, getPosition().y + getEyeHeight(), getPosition().z);
    const float half = width * 0.5f;
    const Vector3f look = getLookDirection();
    // the client only attacks what its look ray hits: from inside the box, the nearest point can be far off the look
    if (ScriptRaycast::intersectBox(eye, look, Vector3f(targetFeet.x - half, targetFeet.y, targetFeet.z - half),
                                    Vector3f(targetFeet.x + half, targetFeet.y + height, targetFeet.z + half))
        >= 0.0f)
        return true;

    const Vector3f closest(std::clamp(eye.x, targetFeet.x - half, targetFeet.x + half),
                           std::clamp(eye.y, targetFeet.y, targetFeet.y + height),
                           std::clamp(eye.z, targetFeet.z - half, targetFeet.z + half));
    const Vector3f toTarget(closest.x - eye.x, closest.y - eye.y, closest.z - eye.z);
    const float length = std::sqrt(toTarget.x * toTarget.x + toTarget.y * toTarget.y + toTarget.z * toTarget.z);
    if (length < FACING_MIN_DISTANCE)
        return true;

    return (look.x * toTarget.x + look.y * toTarget.y + look.z * toTarget.z) / length >= threshold;
}

bool ServerPlayer::_attackCancelled(ServerNetworkHandler &owner, Actor &target) {
    EventSignal<PlayerAttackEntityBeforeEvent> &attack = owner.getEventBus().before().mPlayerAttackEntity;
    if (!attack.hasSubscribers())
        return false;
    PlayerAttackEntityBeforeEvent event(*this, target, getInventory().getItemInHand());
    attack.emit(event);
    return event.isCancelled();
}

void ServerPlayer::_emitHitEntity(ServerNetworkHandler &owner, Actor &target) {
    EventSignal<PlayerHitEntityAfterEvent> &hit = owner.getEventBus().after().mPlayerHitEntity;
    if (!hit.hasSubscribers())
        return;
    PlayerHitEntityAfterEvent event(*this, target);
    hit.emit(event);
}

// a punched projectile: shulker bullets break, fireballs and wind charges fly back the way the player looks
bool ServerPlayer::_attackProjectile(ServerNetworkHandler &owner, ServerActor &target, bool checkReach) {
    auto *projectile = dynamic_cast<ProjectileActor *>(&target);
    if (projectile == nullptr)
        return false;
    const Vector3f delta(target.getPosition().x - getPosition().x, target.getPosition().y - getPosition().y,
                         target.getPosition().z - getPosition().z);
    if (checkReach && delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > MAX_REACH * MAX_REACH)
        return false;
    const ActorSize size = target.getSize();
    if (checkReach && !_isFacing(owner, target.getPosition(), size.mWidth, size.mHeight))
        return false;
    if (_attackCancelled(owner, target))
        return false;
    return projectile->onMeleeHit(owner, *this);
}

void ServerPlayer::_reportAttackSwing(ServerNetworkHandler &owner) {
    mInputState.mAttackSwingReported = true;
    owner.getScriptEngine().onPlayerSwingStart(*this, "Attack");
}

namespace {
    // the thump of a hit, or the lighter one of a hit that does nothing; the game only knows both for a player
    void playAttackSound(ServerNetworkHandler &owner, const Actor &target, float targetHeight, bool landed) {
        Vector3f middle = target.getPosition();
        middle.y += targetHeight / 2.0f;
        owner.playLevelSound(owner.getLevelFor(target),
                             landed ? LevelSoundEvent::ATTACK_STRONG : LevelSoundEvent::ATTACK_NODAMAGE, middle,
                             "minecraft:player");
    }
}

bool ServerPlayer::attackActor(ServerNetworkHandler &owner, uint64_t targetRuntimeId, bool checkReach) {
    ActorEventPacket swing;
    swing.mRuntimeActorId = getRuntimeId();
    swing.mEventId = (uint8_t) EntityEventType::ArmSwing;
    swing.mEventData = 0;
    swing.mHasFirePosition = false;
    owner.sendToActorViewers(*this, swing, false);

    if (!isSpawned() || isDead() || isSpectator())
        return false;

    lowerShieldForSwing();

    ServerPlayer *victim = nullptr;
    for (auto &entry: owner.getPlayers()) {
        // same world and dimension only: else a client could attack across dimensions and worlds, pvp-off ones included
        if (entry.second.getRuntimeId() == targetRuntimeId && entry.second.sharesLevelWith(*this)) {
            victim = &entry.second;
            break;
        }
    }

    if (victim == nullptr) {
        for (auto &entry: owner.getActorMap()) {
            ServerActor &target = *entry.second;
            if (target.getRuntimeId() != targetRuntimeId || !target.isAlive() || !target.sharesLevelWith(*this))
                continue;
            if (target.isProjectile())
                return _attackProjectile(owner, target, checkReach);

            const Vector3f actorDelta(target.getPosition().x - getPosition().x,
                                      target.getPosition().y - getPosition().y,
                                      target.getPosition().z - getPosition().z);
            if (checkReach
                && actorDelta.x * actorDelta.x + actorDelta.y * actorDelta.y + actorDelta.z * actorDelta.z
                           > MAX_REACH * MAX_REACH)
                return false;

            const ActorSize size = target.getSize();
            if (checkReach && !_isFacing(owner, target.getPosition(), size.mWidth, size.mHeight))
                return false;

            _reportAttackSwing(owner);
            if (_attackCancelled(owner, target))
                return false;
            owner.getScriptEngine().onEntityHitEntity(*this, target);
            _emitHitEntity(owner, target);
            if (!target.isAlive())
                return false;

            const ItemStack &weapon = getInventory().getItemInHand();
            const ItemData *weaponData = weapon.isAir() || weapon.mDefinition == nullptr
                                                 ? nullptr
                                                 : ItemDataTable::find(weapon.mDefinition->getIdentifier());
            const Item *weaponType = weapon.isAir() || weapon.mDefinition == nullptr
                                             ? nullptr
                                             : VanillaItems::fromIdentifier(weapon.mDefinition->getIdentifier());
            float attackDamage = weaponBaseDamage(mDefinition.getUnarmedDamage(), weapon, weaponData);
            if (weaponType != nullptr)
                attackDamage = std::max(0.0f, attackDamage + weaponType->getAttackDamageBonus(weapon, *this));

            attackDamage = _applyAttackerModifiers(attackDamage + target.getMeleeEnchantmentBonus(weapon));

            const bool critical = _isCriticalHit();
            const bool magic = target.getMeleeEnchantmentBonus(weapon) > 0.0f;
            const float healthBefore = target.getHealth();
            const float armorEfficiency = weaponType == nullptr ? 1.0f : weaponType->getArmorEfficiency(weapon);
            const bool landed = owner.damageActor(
                    target, attackDamage,
                    meleeSourceOf(*this, target, weaponType)
                            .withArmorEfficiency(armorEfficiency)
                            .withKnockbackLevel(knockbackLevelOf(*this, weapon)));
            // an armor stand has its own
            if (dynamic_cast<const ArmorStandActor *>(&target) == nullptr)
                playAttackSound(owner, target, size.mHeight, landed);
            const bool hurt = target.getHealth() < healthBefore;
            if (hurt)
                exhaust(mExhaustionCosts->mAttack);
            if (hurt && critical)
                broadcastAnimation(owner, target, AnimatePacket::Action::CriticalHit);
            if (hurt && magic)
                broadcastAnimation(owner, target, AnimatePacket::Action::MagicCriticalHit);
            if (target.isAlive())
                target.onMeleeEnchantmentHit(weapon);
            if (weaponType != nullptr && landed)
                weaponType->onPostAttack(owner, *this, target, attackDamage, weapon);

            const int32_t weaponWear = weaponType != nullptr && !weaponType->wearsOnAttack()                 ? 0
                                       : (weaponData != nullptr && weaponData->mToolType == ToolType::Sword) ? 1
                                                                                                             : 2;
            owner.damagePlayerHeldItem(*this, owner.getScriptEngine().onItemHitEntity(*this, target, hurt, weaponWear));
            return true;
        }
    }

    if (victim == nullptr || victim == this || !victim->isSpawned() || victim->isDead()
        || victim->isSpectator()
        || victim->isCreative())
        return false;

    // pvp is read from the victim's world: a victim in a pvp-disabled world must be protected
    if (!owner.getWorldFor(*victim).getOverworld().getGameRules().getBool("pvp"))
        return false;

    const Vector3f delta(victim->getPosition().x - getPosition().x, victim->getPosition().y - getPosition().y,
                         victim->getPosition().z - getPosition().z);
    if (checkReach && delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > MAX_REACH * MAX_REACH)
        return false;

    if (checkReach && !_isFacing(owner, victim->getPosition(), victim->getBodyWidth(), victim->getBodyHeight()))
        return false;

    _reportAttackSwing(owner);
    if (_attackCancelled(owner, *victim))
        return false;
    owner.getScriptEngine().onEntityHitEntity(*this, *victim);
    _emitHitEntity(owner, *victim);
    if (victim->isDead())
        return false;

    const ItemStack &held = getInventory().getItemInHand();
    const ItemData *data = held.isAir() || held.mDefinition == nullptr
                                   ? nullptr
                                   : ItemDataTable::find(held.mDefinition->getIdentifier());
    const Item *heldType = held.isAir() || held.mDefinition == nullptr
                                   ? nullptr
                                   : VanillaItems::fromIdentifier(held.mDefinition->getIdentifier());
    float damage = weaponBaseDamage(mDefinition.getUnarmedDamage(), held, data);

    if (heldType != nullptr)
        damage = std::max(0.0f, damage + heldType->getAttackDamageBonus(held, *this));

    damage = _applyAttackerModifiers(damage + victim->getMeleeEnchantmentBonus(held));

    const float effectiveDamage = victim->getNoDamageTicks() > 0 ? damage - victim->getLastDamageAmount() : damage;
    const float armorEfficiency = heldType == nullptr ? 1.0f : heldType->getArmorEfficiency(held);
    const ActorDamageSource source = meleeSourceOf(*this, *victim, heldType)
                                             .withArmorEfficiency(armorEfficiency)
                                             .withKnockbackLevel(knockbackLevelOf(*this, held));

    const DamageResult result = owner.hurt(*victim, damage, source);
    // a shield that stops the hit makes its own sound
    if (result != DamageResult::Blocked)
        playAttackSound(owner, *victim, victim->getBodyHeight(), result != DamageResult::Ignored);
    if (result == DamageResult::Ignored)
        return false;

    const int32_t weaponWear = heldType != nullptr && !heldType->wearsOnAttack()         ? 0
                               : (data != nullptr && data->mToolType == ToolType::Sword) ? 1
                                                                                         : 2;
    if (result == DamageResult::Blocked) {
        owner.damagePlayerHeldItem(*this, owner.getScriptEngine().onItemHitEntity(*this, *victim, false, weaponWear));
        return true;
    }

    if (heldType != nullptr)
        heldType->onPostAttack(owner, *this, *victim, effectiveDamage, held);

    owner.damagePlayerHeldItem(*this, owner.getScriptEngine().onItemHitEntity(*this, *victim, true, weaponWear));
    exhaust(mExhaustionCosts->mAttack);

    if (victim->isDead())
        return true;

    const bool wasOnFire = victim->isOnFire();
    victim->onMeleeEnchantmentHit(held);
    if (wasOnFire != victim->isOnFire())
        owner._sendEntityData(*victim);

    if (_isCriticalHit())
        broadcastAnimation(owner, *victim, AnimatePacket::Action::CriticalHit);
    if (victim->getMeleeEnchantmentBonus(held) > 0.0f)
        broadcastAnimation(owner, *victim, AnimatePacket::Action::MagicCriticalHit);
    return true;
}

namespace {
    const char *const SHIELD = "minecraft:shield";
    // the shield notes a tick late that it is up, then takes five more to stop anything
    const int32_t SHIELD_RAISE_TICKS = 6;
    // what a stopped hit does to the one who struck: harder than a plain hit
    const KnockbackPreset SHIELD_KNOCKBACK = {0.6f, 0.6f, 0.4f, 0.5f};

    bool isShield(const ItemStack &item) {
        return !item.isAir() && item.mDefinition != nullptr && item.mDefinition->getIdentifier() == SHIELD;
    }

    // attacks, projectiles, explosions, thorns, fireworks and the spines of a pufferfish; magic, sonic booms and the
    // rest go through
    bool stopsAtShields(const ActorDamageSource &source) {
        if (source.mCause.empty())
            return !DamageCause::matches("magic", source) && !DamageCause::matches("sonic_boom", source)
                   && source.mDeathMessageKey != "death.attack.indirectMagic";
        if (source.mCause == "contact")
            return dynamic_cast<const PufferfishActor *>(source.mAttacker) != nullptr;
        for (const char *cause: {"entity_attack", "projectile", "entity_explosion", "block_explosion", "thorns",
                                 "fireworks"}) {
            if (source.mCause == cause)
                return true;
        }
        return false;
    }

    bool holdsAxe(const Actor &attacker) {
        const ItemStack *held = nullptr;
        if (attacker.isPlayer())
            held = &static_cast<const ServerPlayer &>(attacker).getInventory().getItemInHand();
        else if (const auto *mob = dynamic_cast<const MobActor *>(&attacker))
            held = &mob->getEquipment().getSlot(MobEquipment::MAINHAND);
        if (held == nullptr || held->isAir() || held->mDefinition == nullptr)
            return false;
        const ItemData *data = ItemDataTable::find(held->mDefinition->getIdentifier());
        return data != nullptr && data->mToolType == ToolType::Axe;
    }
}

const ItemStack *ServerPlayer::_findShield() const {
    const PlayerInventory &inventory = mInventory;
    if (isShield(inventory.getOffhand()))
        return &inventory.getOffhand();
    return isShield(inventory.getItemInHand()) ? &inventory.getItemInHand() : nullptr;
}

bool ServerPlayer::_shouldRaiseShield(int64_t currentTick) const {
    const ActorFlags &flags = getFlags();
    if (!isSpawned() || isDead() || isSpectator() || mSwingTicks > 0 || flags.get(ActorFlag::UsingItem)
        || flags.get(ActorFlag::Swimming))
        return false;

    // a rider holds it up all the time
    const bool onScaffolding = flags.get(ActorFlag::InScaffolding) || flags.get(ActorFlag::OverScaffolding);
    if (!isRiding() && (!flags.get(ActorFlag::Sneaking) || onScaffolding))
        return false;

    const ItemStack *shield = _findShield();
    return shield != nullptr && !hasItemCooldown(*shield, currentTick);
}

bool ServerPlayer::isBlockingWithShield() const {
    return getFlags().get(ActorFlag::Blocking) && mShieldTicks >= SHIELD_RAISE_TICKS && _findShield() != nullptr;
}

void ServerPlayer::tickShield(ServerNetworkHandler &owner) {
    ActorFlags &flags = getFlags();
    const int64_t previousBits = flags.getHighBits();
    const bool wasBlocking = flags.get(ActorFlag::Blocking);
    const int32_t previousTicks = mShieldTicks;
    mShieldTicks = wasBlocking ? previousTicks + 1 : 0;

    // a hit on the shield shows for one tick
    flags.set(ActorFlag::BlockedUsingShield, false);
    flags.set(ActorFlag::BlockedUsingDamagedShield, false);

    const bool blocking = _shouldRaiseShield(owner.getCurrentTick());
    const bool noted = mShieldTicks == 1 || (mShieldTicks == 0 && previousTicks > 0);
    flags.set(ActorFlag::TransitionBlocking, noted || (blocking && !wasBlocking));
    flags.set(ActorFlag::Blocking, blocking);
    if (mSwingTicks > 0)
        --mSwingTicks;

    if (flags.getHighBits() != previousBits)
        owner._sendEntityData(*this);
}

bool ServerPlayer::_damageShield(ServerNetworkHandler &owner, float damage) {
    if (isCreative())
        return false;

    const bool offhand = isShield(mInventory.getOffhand());
    ItemStack shield = offhand ? mInventory.getOffhand() : mInventory.getItemInHand();
    if (!ItemDurability::apply(this, shield, 1 + (int32_t) std::floor(damage)))
        return false;

    if (shield.isAir())
        owner.playLevelSound(owner.getLevelFor(*this), LevelSoundEvent::BREAK, getPosition(), PLAYER_IDENTIFIER);
    if (offhand) {
        mInventory.setOffhand(std::move(shield));
        mInventoryManager.syncSlot(InventoryManager::InventoryId::Offhand, 0);
    } else {
        const int slot = mInventory.getSelectedSlot();
        mInventory.setItem(slot, std::move(shield));
        mInventoryManager.syncSlot(InventoryManager::InventoryId::Inventory, slot);
    }
    return true;
}

bool ServerPlayer::blockWithShield(ServerNetworkHandler &owner, float damage, const ActorDamageSource &source) {
    if (!source.mOrigin.has_value() || !isBlockingWithShield() || !stopsAtShields(source))
        return false;

    // a projectile is stopped by the side its shooter stands on
    const Vector3f position = getPosition();
    const Vector3f from = source.mProjectile && source.mAttacker != nullptr ? source.mAttacker->getPosition()
                                                                            : *source.mOrigin;
    const float yaw = getRotation().y * MathConstants::DEGREES_TO_RADIANS_F;
    if (-std::sin(yaw) * (from.x - position.x) + std::cos(yaw) * (from.z - position.z) <= 0.0f)
        return false;

    Level &level = owner.getLevelFor(*this);
    owner.playNamedSound(level, PlaySoundName::SHIELD_BLOCK, position, 1.0f, 1.0f);

    if (!source.mProjectile && source.mAttacker != nullptr) {
        const Vector3f attacker = source.mAttacker->getPosition();
        owner.knockBack(*source.mAttacker, attacker.x - position.x, attacker.z - position.z, SHIELD_KNOCKBACK);
        const ItemStack *shield = _findShield();
        if (shield != nullptr && holdsAxe(*source.mAttacker)) {
            owner.playLevelSound(level, LevelSoundEvent::BREAK, getEyePosition(), PLAYER_IDENTIFIER);
            startItemCooldown(*shield, owner.getCurrentTick());
        }
    }

    getFlags().set(ActorFlag::BlockedUsingShield, true);
    if (_damageShield(owner, damage))
        getFlags().set(ActorFlag::BlockedUsingDamagedShield, true);
    owner._sendEntityData(*this);

    const auto *projectile = source.mProjectile ? dynamic_cast<const ServerActor *>(source.mDamager) : nullptr;
    return projectile == nullptr || projectile->getProjectileData().mPiercingLevel <= 0;
}

void ServerPlayer::startSpinAttack(ServerNetworkHandler &owner) {
    mSpinAttackTicks = 0;
    getFlags().set(ActorFlag::SpinAttack, true);
    resetFallDistance();
    owner._sendEntityData(*this);
}

void ServerPlayer::tickSpinAttack(ServerNetworkHandler &owner) {
    if (!getFlags().get(ActorFlag::SpinAttack))
        return;

    resetFallDistance();

    const size_t hits = isDead() ? 0 : _hitSpinTargets(owner);
    if (hits > 0) {
        // thrown back the way it came, a fifth as fast, once per actor hit
        Vector3f motion = mHasSimulatedVelocity ? mSimulatedVelocity : getMotion();
        for (size_t hit = 0; hit < hits; ++hit)
            motion = Vector3f(motion.x * SPIN_ATTACK_BOUNCE, motion.y * SPIN_ATTACK_BOUNCE,
                              motion.z * SPIN_ATTACK_BOUNCE);
        applyServerMotion(owner, motion);
    }

    const int32_t elapsed = mSpinAttackTicks++;
    if (!isDead() && hits == 0 && !hasHorizontalCollision() && elapsed < SPIN_ATTACK_LAST_TICK
        && (elapsed < SPIN_ATTACK_LANDING_TICK || !isOnGround()))
        return;

    getFlags().set(ActorFlag::SpinAttack, false);
    owner._sendEntityData(*this);
}

// a plain attack with the item in hand on every mob and player in the box around the spin
size_t ServerPlayer::_hitSpinTargets(ServerNetworkHandler &owner) {
    const auto boxOf = [](const Vector3f &feet, float width, float height) {
        const float half = width * 0.5f;
        return AxisAlignedBB(feet.x - half, feet.y, feet.z - half, feet.x + half, feet.y + height, feet.z + half);
    };
    const AxisAlignedBB reach = boxOf(getPosition(), getBodyWidth(), getBodyHeight())
                                        .expand(SPIN_ATTACK_REACH, SPIN_ATTACK_REACH, SPIN_ATTACK_REACH);

    // first the list: a hit can remove an actor or add one
    std::vector<uint64_t> targets;
    for (const auto &entry: owner.getActorMap()) {
        const ServerActor &target = *entry.second;
        if (!target.isAlive() || !target.hasKind<MobFlagComponent>() || !target.sharesLevelWith(*this))
            continue;
        const ActorSize size = target.getSize();
        if (boxOf(target.getPosition(), size.mWidth, size.mHeight).intersectsWith(reach))
            targets.push_back(target.getRuntimeId());
    }
    for (const auto &entry: owner.getPlayers()) {
        const ServerPlayer &target = entry.second;
        if (&target != this && target.isSpawned() && !target.isDead() && !target.isSpectator()
            && target.sharesLevelWith(*this)
            && boxOf(target.getPosition(), target.getBodyWidth(), target.getBodyHeight()).intersectsWith(reach))
            targets.push_back(target.getRuntimeId());
    }

    for (const uint64_t target: targets)
        attackActor(owner, target, false);
    return targets.size();
}

void ServerPlayer::teleport(ServerNetworkHandler &owner, const Vector3f &position, MovePlayerTeleportationCause cause) {
    Actor::teleport(position);
    // the destination decides the ground: a player grounded before is not assumed grounded after
    setOnGround(MovementHandler::checkLoadedGroundState(owner.getLevelFor(*this), position, this));
    markTeleported();
    clearPendingMove();

    MovePlayerPacket packet;
    packet.mRuntimeActorId = (int64_t) getRuntimeId();
    const float baseOffset = isSleeping() ? MovementPhysics::PLAYER_SLEEPING_BASE_OFFSET
                                          : MovementPhysics::PLAYER_BASE_OFFSET;
    packet.mPosition = Vector3f(getPosition().x, getPosition().y + baseOffset, getPosition().z);
    packet.mRotation = getRotation();
    packet.mMode = MovePlayerMode::Teleport;
    packet.mOnGround = isOnGround();
    packet.mTeleportationCause = cause;
    packet.mActorType = 0;
    const int64_t inputTick = mMovementInputs.lastProcessedTick();
    packet.mTick = inputTick < 0 ? 0 : (uint64_t) inputTick;
    owner.getNetworkHandler().send(getNetworkIdentifier(), packet, owner.getCodecContext());

    ChunkStreamHandler::handleTeleport(owner, *this);
}

void ServerPlayer::applyServerMotion(ServerNetworkHandler &owner, const Vector3f &motion) {
    setMotion(motion);
    const int64_t inputTick = std::max(mMovementInputs.lastReceivedTick(), mMovementInputs.lastProcessedTick());
    mPendingServerMotion = motion;
    mPendingServerMotionTick = inputTick + 1;
    mHasPendingServerMotion = true;
    if (inputTick >= 0)
        getMovementValidator().onMovementEffect((uint64_t) inputTick);

    SetActorMotionPacket packet;
    packet.mRuntimeActorId = (int64_t) getRuntimeId();
    packet.mMotion = motion;
    packet.mTick = inputTick < 0 ? 0 : (uint64_t) inputTick;
    owner.getNetworkHandler().send(getNetworkIdentifier(), packet, owner.getCodecContext());
}

void ServerPlayer::startMovementEffect(ServerNetworkHandler &owner, MovementEffectType type, int32_t duration,
                                       int64_t afterTick) {
    MovementEffectsComponent::Effect &effect = _entity().get<MovementEffectsComponent>().mEffects.at((size_t) type);
    const int64_t lastTick = afterTick + duration;
    if (lastTick < effect.mLastTick)
        return;

    if (effect.mLastTick < afterTick)
        effect.mFirstTick = afterTick + 1;
    effect.mLastTick = lastTick;
    const uint64_t frame = (uint64_t) std::max<int64_t>(0, afterTick);
    getMovementValidator().onMovementEffect(frame);

    MovementEffectPacket packet;
    packet.mActorRuntimeId = getRuntimeId();
    packet.mEffectType = type;
    packet.mDuration = (uint32_t) duration;
    packet.mTick = frame;
    owner.getNetworkHandler().send(getNetworkIdentifier(), packet, owner.getCodecContext());
}

bool ServerPlayer::hasMovementEffect(MovementEffectType type, int64_t inputTick) const {
    const MovementEffectsComponent::Effect &effect = _entity().get<MovementEffectsComponent>().mEffects.at((size_t) type);
    return inputTick >= effect.mFirstTick && inputTick <= effect.mLastTick;
}

ScanForDolphinTimerComponent &ServerPlayer::getDolphinScan() {
    return _entity().get<ScanForDolphinTimerComponent>();
}

FallFlyTicksComponent &ServerPlayer::getFallFlyTicks() {
    return _entity().get<FallFlyTicksComponent>();
}

int64_t ServerPlayer::trackGlideStart(int64_t currentTick) {
    return _entity().get_or_emplace<ElytraFlightTimeTicksComponent>(currentTick).mStartTick;
}

void ServerPlayer::endGlide() {
    _entity().remove<ElytraFlightTimeTicksComponent>();
}

void ServerPlayer::syncEffects() {
    if (mSender == nullptr)
        return;
    for (const auto &entry: getEffects().getAll()) {
        const MobEffectInstance &effect = entry.second;
        MobEffectPacket packet;
        packet.mRuntimeActorId = getRuntimeId();
        packet.mEvent = MobEffectPacket::Event::Add;
        packet.mEffectId = (int32_t) effect.mId;
        packet.mAmplifier = effect.mAmplifier;
        packet.mParticles = effect.mParticles;
        packet.mDuration = effect.mDuration;
        packet.mAmbient = effect.mAmbient;
        mSender->sendPacketTo(mId, packet);
    }
}

bool ServerPlayer::hasItemCooldown(const ItemStack &item, int64_t currentTick) const {
    return getItemCooldownRemaining(item, currentTick) > 0;
}

namespace {
    std::string cooldownCategory(const std::string &category) {
        return category.find(':') == std::string::npos ? "minecraft:" + category : category;
    }

    // an item without a category of its own waits alone
    std::string cooldownCategory(const std::string &identifier, const CooldownItemComponent *cooldown) {
        if (cooldown != nullptr && !cooldown->getCategory().empty())
            return cooldownCategory(cooldown->getCategory());
        const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(identifier);
        return custom == nullptr || custom->mCooldownCategory.empty() ? identifier
                                                                      : cooldownCategory(custom->mCooldownCategory);
    }
}

int ServerPlayer::getItemCooldownRemaining(const ItemStack &item, int64_t currentTick) const {
    if (item.isAir() || item.mDefinition == nullptr || mCooldowns->mEndTicks.empty())
        return 0;

    const std::string &identifier = item.mDefinition->getIdentifier();
    return getCooldownRemaining(
            cooldownCategory(identifier, ItemDataTable::getComponents(identifier).get<CooldownItemComponent>()),
            currentTick);
}

int ServerPlayer::getCooldownRemaining(const std::string &category, int64_t currentTick) const {
    const auto it = mCooldowns->mEndTicks.find(cooldownCategory(category));
    if (it == mCooldowns->mEndTicks.end() || it->second <= currentTick)
        return 0;

    const int64_t remaining = it->second - currentTick;
    return remaining > std::numeric_limits<int>::max() ? std::numeric_limits<int>::max() : (int) remaining;
}

void ServerPlayer::startItemCooldown(const ItemStack &item, int64_t currentTick, int ticks) {
    if (item.isAir() || item.mDefinition == nullptr)
        return;

    const std::string &identifier = item.mDefinition->getIdentifier();
    const CooldownItemComponent *cooldown = ItemDataTable::getComponents(identifier).get<CooldownItemComponent>();
    startCooldown(cooldownCategory(identifier, cooldown), currentTick,
                  ticks > 0 ? ticks : (cooldown != nullptr ? cooldown->getDurationTicks() : 0));
}

void ServerPlayer::startCooldown(const std::string &category, int64_t currentTick, int ticks) {
    if (ticks <= 0)
        return;

    PlayerStartItemCooldownPacket packet;
    packet.mItemCategory = cooldownCategory(category);
    packet.mCooldownDuration = ticks;
    mCooldowns->mEndTicks[packet.mItemCategory] = currentTick + ticks;
    if (mSender != nullptr)
        mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::tickItemCooldowns(int64_t currentTick) {
    std::erase_if(mCooldowns->mEndTicks, [currentTick](const auto &entry) { return entry.second <= currentTick; });
}

Vector3i ServerPlayer::getSpawnStandPositionHere() const {
    const Vector3f &position = getPosition();
    return Vector3i((int32_t) std::floor(position.x), (int32_t) std::ceil(position.y),
                    (int32_t) std::floor(position.z));
}

void ServerPlayer::consumeOneHeldItem() {
    if (isCreative())
        return;

    ItemStack held = mInventory.getItemInHand();
    if (held.isAir())
        return;

    held.mCount -= 1;
    if (held.mCount <= 0)
        mInventory.setItemInHand(ItemStack::air());
    else
        mInventory.setItemInHand(std::move(held));

    getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, mInventory.getSelectedSlot());
}

void ServerPlayer::sendMessage(const std::string &message) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Raw;
    text.mMessage = message;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendTranslation(const std::string &key, const std::vector<std::string> &parameters) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Translation;
    text.mMessage = key;
    text.mParameters = parameters;
    text.mNeedsTranslation = true;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendTranslatable(const Translatable &translatable) {
    const Localization &localization = Localization::getInstance();
    const Localization::LocaleId locale = localization.resolveLocale(getLocale());
    if (translatable.mClientSide)
        sendTranslation(translatable.mKey, localization.clientParameters(translatable, locale));
    else
        sendMessage(localization.resolveTranslatable(translatable, locale));
}

void ServerPlayer::sendTip(const std::string &message) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Tip;
    text.mMessage = message;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendPopup(const std::string &message) {
    if (mSender == nullptr)
        return;

    TextPacket text;
    text.mType = TextPacket::Type::Popup;
    text.mMessage = message;
    mSender->sendPacketTo(mId, text);
}

void ServerPlayer::sendTitle(const std::string &title, const std::string &subtitle, int32_t fadeInTime,
                             int32_t stayTime, int32_t fadeOutTime) {
    if (mSender == nullptr)
        return;

    SetTitlePacket times;
    times.mType = SetTitlePacket::Type::Times;
    times.mFadeInTime = fadeInTime;
    times.mStayTime = stayTime;
    times.mFadeOutTime = fadeOutTime;
    mSender->sendPacketTo(mId, times);

    if (!subtitle.empty()) {
        SetTitlePacket subtitlePacket;
        subtitlePacket.mType = SetTitlePacket::Type::Subtitle;
        subtitlePacket.mText = subtitle;
        mSender->sendPacketTo(mId, subtitlePacket);
    }

    SetTitlePacket titlePacket;
    titlePacket.mType = SetTitlePacket::Type::Title;
    titlePacket.mText = title;
    mSender->sendPacketTo(mId, titlePacket);
}

void ServerPlayer::sendTitleText(const std::string &text, bool json) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = json ? SetTitlePacket::Type::TitleJson : SetTitlePacket::Type::Title;
    packet.mText = text;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::sendSubtitle(const std::string &text, bool json) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = json ? SetTitlePacket::Type::SubtitleJson : SetTitlePacket::Type::Subtitle;
    packet.mText = text;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::sendActionBar(const std::string &text, bool json) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = json ? SetTitlePacket::Type::ActionbarJson : SetTitlePacket::Type::Actionbar;
    packet.mText = text;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::setTitleTimes(int32_t fadeInTime, int32_t stayTime, int32_t fadeOutTime) {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = SetTitlePacket::Type::Times;
    packet.mFadeInTime = fadeInTime;
    packet.mStayTime = stayTime;
    packet.mFadeOutTime = fadeOutTime;
    mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::clearTitle() {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = SetTitlePacket::Type::Clear;
    mSender->sendPacketTo(mId, packet);
}

bool ServerPlayer::setInputLocked(int32_t category, bool locked) {
    if (category < 0 || category >= 32)
        return false;
    const uint32_t bit = 1u << category;
    uint32_t &locks = mInputLock->mLocks;
    const uint32_t previous = locks;
    locks = locked ? (locks | bit) : (locks & ~bit);

    UpdateClientInputLocksPacket packet;
    packet.mLockComponentData = (int32_t) locks;
    if (mSender != nullptr)
        mSender->sendPacketTo(mId, packet);
    return locks != previous;
}

void ServerPlayer::setHudVisibility(bool hidden, const std::vector<int32_t> *elements) {
    SetHudPacket packet;
    packet.mVisibility = hidden ? SetHudPacket::HudVisibility::Hide : SetHudPacket::HudVisibility::Reset;
    if (elements != nullptr) {
        packet.mElements = *elements;
    } else {
        for (int32_t element = 0; element < HUD_ELEMENT_COUNT; ++element)
            packet.mElements.push_back(element);
    }
    for (const int32_t element: packet.mElements) {
        if (element >= 0 && element < HUD_ELEMENT_COUNT)
            mHiddenHudElements[element] = hidden;
    }

    if (mSender != nullptr)
        mSender->sendPacketTo(mId, packet);
}

void ServerPlayer::resetTitle() {
    if (mSender == nullptr)
        return;

    SetTitlePacket packet;
    packet.mType = SetTitlePacket::Type::Reset;
    mSender->sendPacketTo(mId, packet);
}

Tag ServerPlayer::saveNbt(const std::string &levelName) const {
    Tag data = Tag::ofCompound();

    data.putLong(FalconDataVersion::TAG, FalconDataVersion::CURRENT);
    data.putString("identifier", "minecraft:player");
    data.putLong("UniqueID", getUniqueId());
    const Vector3f &position = getPosition();
    const Vector3f &motion = getMotion();
    data.put(TAG_POS, floatList(position.x, position.y, position.z));
    data.put(TAG_MOTION, floatList(motion.x, motion.y, motion.z));
    const Vector3f rotation = getRotation();
    data.put(TAG_ROTATION, floatList(rotation.x, rotation.y, rotation.z));

    mDefinition.saveNbt(data);
    DefinitionTimer::save(_entity(), data);
    data.putFloat(TAG_HEALTH, getAttributes().get("minecraft:health"));
    data.putInt(TAG_AIR, getAirSupply());
    mWardenTracker->mTracker.save(data);
    data.putString(TAG_LEVEL, levelName);
    data.putInt("DimensionId", Dimension::toId(getDimension()));
    data.putInt(TAG_GAME_MODE, getGameType());
    data.putInt(TAG_TIME_SINCE_REST, mInsomnia->mTicks);
    data.putBool("HasSeenCredits", mSeenEndCredits);
    data.putLong(TAG_FIRST_PLAYED, mFirstPlayed == 0 ? currentTimeMillis() : mFirstPlayed);
    data.putLong(TAG_LAST_PLAYED, currentTimeMillis());
    data.putString(TAG_LAST_KNOWN_XUID, getXuid());
    data.putString(TAG_NAME, mName);

    // block position, dimension, then where the player stood
    if (mHasSpawnPoint) {
        const Vector3i block = mHasSpawnBlock ? mSpawnPoint
                                              : Vector3i(UNSET_SPAWN_COORDINATE, UNSET_SPAWN_COORDINATE,
                                                         UNSET_SPAWN_COORDINATE);
        data.putInt(TAG_SPAWN_BLOCK_X, block.x);
        data.putInt(TAG_SPAWN_BLOCK_Y, block.y);
        data.putInt(TAG_SPAWN_BLOCK_Z, block.z);
        data.putInt(TAG_SPAWN_DIMENSION, Dimension::toId(mSpawnDimension));
        data.putInt(TAG_SPAWN_X, mSpawnStandPosition.x);
        data.putInt(TAG_SPAWN_Y, mSpawnStandPosition.y);
        data.putInt(TAG_SPAWN_Z, mSpawnStandPosition.z);
        data.putString(TAG_SPAWN_LEVEL, mSpawnWorld);
    }

    data.putInt(TAG_FOOD_LEVEL, (int32_t) getFood());
    data.putFloat(TAG_FOOD_EXHAUSTION_LEVEL, getExhaustion());
    data.putFloat(TAG_FOOD_SATURATION_LEVEL, getSaturation());
    data.putInt(TAG_FOOD_TICK_TIMER, mFoodTickTimer);
    data.putShort(TAG_FIRE, (int16_t) getFireTicks());

    data.putInt(TAG_XP_LEVEL, mExperience.getXpLevel());
    data.putFloat(TAG_XP_PROGRESS, mExperience.getXpProgress());
    data.putInt(TAG_LIFETIME_XP_TOTAL, mExperience.getLifetimeTotalXp());

    Tag inventory = Tag::ofList(Tag::Type::Compound);

    for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; slot++) {
        const ItemStack &item = mInventory.getItem(slot);
        if (!item.isAir())
            inventory.addToList(ItemStackNbt::write(item, slot));
    }

    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; slot++) {
        const ItemStack &item = mInventory.getArmor(slot);
        if (!item.isAir())
            inventory.addToList(ItemStackNbt::write(item, PlayerInventory::CONTAINER_SIZE + slot));
    }

    if (!mInventory.getBodyArmor().isAir())
        inventory.addToList(ItemStackNbt::write(mInventory.getBodyArmor(), PlayerInventory::SAVED_BODY_SLOT));

    data.put(TAG_INVENTORY, inventory);
    data.put(TAG_OFF_INVENTORY, ItemStackNbt::write(mInventory.getOffhand(), 0));
    data.putInt(TAG_SELECTED_SLOT, mInventory.getSelectedSlot());

    const SimpleContainerInventory *enderChest = EnderChestInventoryStore::getInstance().find(getUniqueId());
    if (enderChest != nullptr)
        data.put(TAG_ENDER_ITEMS, enderChest->saveItems());
    else
        data.put(TAG_ENDER_ITEMS, Tag::ofList(Tag::Type::Compound));

    Tag activeEffects = Tag::ofList(Tag::Type::Compound);
    for (const auto &entry: getEffects().getAll()) {
        const MobEffectInstance &effect = entry.second;
        Tag value = Tag::ofCompound();
        value.putByte("Id", (int8_t) effect.mId);
        value.putInt("Duration", effect.mDuration);
        value.putByte("Amplifier", (int8_t) effect.mAmplifier);
        value.putByte("Ambient", effect.mAmbient ? 1 : 0);
        value.putByte("ShowParticles", effect.mParticles ? 1 : 0);
        activeEffects.addToList(std::move(value));
    }
    data.put(TAG_ACTIVE_EFFECTS, activeEffects);

    if (const auto *schema = getPropertySchema()) {
        Tag properties = mPropertyComponent->mValues.toNbt(*schema);
        if (!properties.getKeys().empty())
            data.put("properties", std::move(properties));
    }

    data.put("DynamicProperties", serializeDynamicProperties(mDynamicPropertiesComponent->mValues));
    saveTags(data);
    getRecipeUnlocks().save(data);
    FogStack::save(mFog->mStack, data);

    return data;
}

void ServerPlayer::loadNbt(const Tag &data, const PacketCodecContext &context) {
    const Tag *dynamicProperties = data.get("DynamicProperties");
    if (dynamicProperties != nullptr)
        deserializeDynamicProperties(*dynamicProperties, mDynamicPropertiesComponent->mValues);

    if (data.getType() != Tag::Type::Compound)
        return;

    mPropertyComponent->mValues = ActorPropertyValues();
    const auto *properties = data.get("properties");
    if (const auto *schema = getPropertySchema(); properties != nullptr && properties->isCompound() && schema != nullptr)
        mPropertyComponent->mValues.loadNbt(*properties, *schema);

    if (data.contains("UniqueID"))
        setUniqueId(data.getLong("UniqueID"));

    loadTags(data);
    getRecipeUnlocks().load(data);
    mWardenTracker->mTracker.load(data);
    FogStack::load(mFog->mStack, data);

    const Vector3f position = getPosition();
    setPosition(Vector3f(listValue(data, TAG_POS, 0, position.x), listValue(data, TAG_POS, 1, position.y),
                         listValue(data, TAG_POS, 2, position.z)));

    setMotion(Vector3f(listValue(data, TAG_MOTION, 0, 0.0f), listValue(data, TAG_MOTION, 1, 0.0f),
                       listValue(data, TAG_MOTION, 2, 0.0f)));

    setRotation(Vector3f(listValue(data, TAG_ROTATION, 0, 0.0f), listValue(data, TAG_ROTATION, 1, 0.0f),
                         listValue(data, TAG_ROTATION, 2, 0.0f)));

    setDimension(Dimension::fromId(data.getInt("DimensionId", 0)));

    // before the health: a group can raise its maximum
    mDefinitionStarted = true;
    mDefinition.loadNbt(data);
    DefinitionTimer::load(_entity(), data);
    initializeAttributes();
    *mExhaustionCosts = mDefinition.getExhaustionCosts();
    const float storedHealth = data.getFloat(TAG_HEALTH, getHealth());
    getAttributes().set("minecraft:health", storedHealth);
    setAirSupply(std::clamp(data.getInt(TAG_AIR, MAX_AIR_SUPPLY), -20, MAX_AIR_SUPPLY));
    setGameType(data.getInt(TAG_GAME_MODE, getGameType()));
    mInsomnia->mTicks = data.getInt(TAG_TIME_SINCE_REST, mInsomnia->mTicks);
    mSeenEndCredits = data.getBool("HasSeenCredits");
    mFirstPlayed = data.getLong(TAG_FIRST_PLAYED, 0);

    mHasSpawnPoint = data.contains(TAG_SPAWN_BLOCK_X) || data.contains(TAG_SPAWN_X);
    if (mHasSpawnPoint) {
        const Vector3i stand(data.getInt(TAG_SPAWN_X, 0), data.getInt(TAG_SPAWN_Y, 0), data.getInt(TAG_SPAWN_Z, 0));
        // older saves only kept the bed head, in SpawnX/Y/Z
        mSpawnPoint = data.contains(TAG_SPAWN_BLOCK_X)
                              ? Vector3i(data.getInt(TAG_SPAWN_BLOCK_X, 0), data.getInt(TAG_SPAWN_BLOCK_Y, 0),
                                         data.getInt(TAG_SPAWN_BLOCK_Z, 0))
                              : stand;
        mSpawnStandPosition = data.contains(TAG_SPAWN_X) ? stand : mSpawnPoint;
        const int32_t dimension = data.getInt(TAG_SPAWN_DIMENSION, 0);
        mSpawnDimension = Dimension::fromId(dimension);
        // INT_MIN block: a /spawnpoint spawn; INT_MIN everywhere in dimension 3: no spawn
        mHasSpawnBlock = mSpawnPoint.x != UNSET_SPAWN_COORDINATE;
        if (!mHasSpawnBlock)
            mSpawnPoint = mSpawnStandPosition;
        if (dimension == UNSET_SPAWN_DIMENSION || mSpawnStandPosition.x == UNSET_SPAWN_COORDINATE)
            mHasSpawnPoint = false;
    }
    mSpawnWorld = data.getString(TAG_SPAWN_LEVEL, data.getString(TAG_LEVEL, std::string()));
    setFireTicks(std::clamp((int) data.getShort(TAG_FIRE, 0), 0, 32767));

    setFood((float) data.getInt(TAG_FOOD_LEVEL, (int32_t) getFood()));
    setExhaustion(data.getFloat(TAG_FOOD_EXHAUSTION_LEVEL, getExhaustion()));
    setSaturation(data.getFloat(TAG_FOOD_SATURATION_LEVEL, getSaturation()));
    setFoodTickTimer(data.getInt(TAG_FOOD_TICK_TIMER, mFoodTickTimer));

    mExperience.setXpAndProgress(data.getInt(TAG_XP_LEVEL, 0), data.getFloat(TAG_XP_PROGRESS, 0.0f));
    mExperience.setLifetimeTotalXp(data.getInt(TAG_LIFETIME_XP_TOTAL, 0));
    syncExperience();

    mInventory.clear();

    const Tag *inventory = data.get(TAG_INVENTORY);
    if (inventory != nullptr && inventory->getType() == Tag::Type::List) {
        for (const Tag &entry: inventory->getList()) {
            const int slot = ItemStackNbt::readSlot(entry);
            if (slot < 0)
                continue;

            ItemStack item = ItemStackNbt::read(entry, context);
            if (item.isAir())
                continue;

            if (slot < PlayerInventory::CONTAINER_SIZE)
                mInventory.setItem(slot, std::move(item));
            else if (slot < PlayerInventory::SAVED_SIZE)
                mInventory.setArmor(slot - PlayerInventory::CONTAINER_SIZE, std::move(item));
            else if (slot == PlayerInventory::SAVED_BODY_SLOT)
                mInventory.setBodyArmor(std::move(item));
        }
    }

    const Tag *offhand = data.get(TAG_OFF_INVENTORY);
    if (offhand != nullptr && offhand->getType() == Tag::Type::Compound)
        mInventory.setOffhand(ItemStackNbt::read(*offhand, context));

    mInventory.setSelectedSlot(data.getInt(TAG_SELECTED_SLOT, 0));

    SimpleContainerInventory &enderChest = EnderChestInventoryStore::getInstance().get(getUniqueId());
    enderChest.clear();

    const Tag *enderItems = data.get(TAG_ENDER_ITEMS);
    if (enderItems != nullptr && enderItems->getType() == Tag::Type::List)
        enderChest.loadItems(*enderItems, context);

    getEffects().clear();
    const Tag *activeEffects = data.get(TAG_ACTIVE_EFFECTS);
    if (activeEffects != nullptr && activeEffects->getType() == Tag::Type::List) {
        for (const Tag &value: activeEffects->getList()) {
            if (value.getType() != Tag::Type::Compound)
                continue;
            const int id = value.getByte("Id", 0);
            if (!isKnownMobEffect(id))
                continue;
            MobEffectInstance effect;
            effect.mId = (MobEffectId) id;
            effect.mDuration = value.getInt("Duration", 0);
            // a byte on disk; /effect goes up to 255
            effect.mAmplifier = (uint8_t) value.getByte("Amplifier", 0);
            effect.mAmbient = value.getByte("Ambient", 0) != 0;
            effect.mParticles = value.getByte("ShowParticles", 1) != 0;
            effect.mInfinite = effect.mDuration < 0;
            addEffect(effect);
        }
    }
    getAttributes().setClamped("minecraft:health", storedHealth);
}

// FilterProfanity defaults to true; a debug timeout counts only above 0
void ServerPlayer::readSyncedClientOptions(const std::string &clientData) {
    mProfanityFilterEnabled = ConnectionRequest::findJsonBool(clientData, "FilterProfanity", true);
    mTextFilteringDebugTimeout = ConnectionRequest::findJsonInt(clientData, "TextFilteringDebugTimeoutMilliSeconds", 0);
}

void ServerPlayer::recordCamera(const CameraInstructionPacket &packet) {
    mCameraState.mPresent = true;
    const std::vector<CameraPreset> &presets = CameraPresetRegistry::getPresets();
    const int32_t preset = packet.mSetInstruction.mPresetRuntimeId;
    if (packet.mHasSetInstruction && preset >= 0 && (size_t) preset < presets.size())
        mCameraState.mPreset = presets[(size_t) preset].mIdentifier;
    if (packet.mHasClear && packet.mClear)
        mCameraState.mPreset = "minecraft:first_person";
}

int32_t ServerPlayer::getControlScheme() const {
    return (int32_t) _entity().get<ControlSchemeComponent>().mScheme;
}

void ServerPlayer::setControlScheme(int32_t scheme) {
    _entity().get<ControlSchemeComponent>().mScheme = (ControlScheme) scheme;
}

void ServerPlayer::_sendControlScheme(ControlScheme scheme) {
    setControlScheme((int32_t) scheme);
    if (mSender == nullptr)
        return;

    ClientboundControlSchemeSetPacket packet;
    packet.mScheme = scheme;
    mSender->sendPacketTo(mId, packet);
}

bool ServerPlayer::chooseControlScheme(ControlScheme scheme) {
    const std::vector<ControlScheme> allowed = CameraPresetRegistry::controlSchemes(mCameraState.mPreset);
    if (std::find(allowed.begin(), allowed.end(), scheme) == allowed.end())
        return false;

    setFlag<ControlSchemeSetByCommandComponent>(_entity(), true);
    _sendControlScheme(scheme);
    return true;
}

bool ServerPlayer::resetControlScheme() {
    const std::vector<ControlScheme> allowed = CameraPresetRegistry::controlSchemes(mCameraState.mPreset);
    if (allowed.empty())
        return false;

    setFlag<ControlSchemeSetByCommandComponent>(_entity(), false);
    _sendControlScheme(allowed.front());
    return true;
}

void ServerPlayer::followCameraControlScheme() {
    const std::vector<ControlScheme> allowed = CameraPresetRegistry::controlSchemes(mCameraState.mPreset);
    const ControlScheme current = (ControlScheme) getControlScheme();
    ControlScheme next = ControlScheme::LockedPlayerRelativeStrafe;
    if (!allowed.empty()) {
        const bool kept = _entity().all_of<ControlSchemeSetByCommandComponent>()
                          && std::find(allowed.begin(), allowed.end(), current) != allowed.end();
        next = kept ? current : allowed.front();
        if (!kept)
            setFlag<ControlSchemeSetByCommandComponent>(_entity(), false);
    }
    if (next != current)
        _sendControlScheme(next);
}

void ServerPlayer::dropCameraControlScheme() {
    if ((ControlScheme) getControlScheme() != ControlScheme::LockedPlayerRelativeStrafe)
        _sendControlScheme(ControlScheme::LockedPlayerRelativeStrafe);
}

int32_t ServerPlayer::takeDeathExperience(ServerNetworkHandler &owner) {
    if (mDeathExperienceTaken || isCreative()
        || owner.getWorldFor(*this).getOverworld().getGameRules().getBool("keepinventory"))
        return 0;
    mDeathExperienceTaken = true;
    return getExperience().getXpDropAmount();
}

void ServerPlayer::clearSculkCatalystState() {
    mDeathExperienceTaken = false;
    _clearSculkCatalystDeathMarker();
}
