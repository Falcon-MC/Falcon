#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Actor.h"
#include "World/Actor/Component/ActorDataFlagComponent.h"
#include "World/Actor/Component/AdmireItemComponent.h"
#include "World/Actor/Component/AreaAttackComponent.h"
#include "World/Actor/Component/CelebrateHuntComponent.h"
#include "World/Actor/Component/DwellerComponent.h"
#include "World/Actor/Component/ExplodeComponent.h"
#include "World/Actor/Component/ActorDefinitionIdentifierComponent.h"
#include "World/Actor/Component/ActorOwnerComponent.h"
#include "World/Actor/Component/ActorLimitedLifetimeComponent.h"
#include "World/Actor/Component/ActorHeadRotationComponent.h"
#include "World/Actor/Component/GoalSelectorComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/AttributesComponent.h"
#include "World/Actor/Component/BlockMovementSlowdownMultiplierComponent.h"
#include "World/Actor/Component/DeathTickingComponent.h"
#include "World/Actor/Component/ActorRotationComponent.h"
#include "World/Actor/Component/DimensionTypeComponent.h"
#include "World/Actor/Component/FallDistanceComponent.h"
#include "World/Actor/Component/HorizontalCollisionFlagComponent.h"
#include "World/Actor/Component/IsDeadFlagComponent.h"
#include "World/Actor/Component/BoostableComponent.h"
#include "World/Actor/Component/DashCooldownTimerComponent.h"
#include "World/Actor/Component/MobBodyRotationComponent.h"
#include "World/Actor/Component/MobEffectsComponent.h"
#include "World/Actor/Component/MobHurtTimeComponent.h"
#include "World/Actor/Component/OnFireComponent.h"
#include "World/Actor/Component/OnGroundFlagComponent.h"
#include "World/Actor/Component/PassengerComponent.h"
#include "World/Actor/Component/PlayerFlagComponents.h"
#include "World/Actor/Component/PortalCooldownDurationComponent.h"
#include "World/Actor/Component/ScanForDolphinTimerComponent.h"
#include "World/Actor/Component/TagsComponent.h"
#include "World/Actor/Component/VehicleComponent.h"
#include "World/Actor/Component/WasHandledBySculkCatalystFlagComponent.h"
#include "World/Actor/Mob/Component/PostMoveMobAiRequestComponent.h"
#include "World/Actor/Misc/ExperienceOrbActor.h"
#include "World/Actor/Misc/PaintingActor.h"
#include "World/Actor/Mob/Hostile/SlimeActor.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/Movement/ActorMovementSystem.h"
#include "World/Actor/Movement/ActorMovementTickNeededComponent.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Component/VehicleInputIntentComponent.h"
#include "World/Actor/Movement/MobMovementFrictionSystem.h"
#include "World/Actor/Component/PushActorsRequestComponent.h"
#include "World/Actor/Movement/PostMoveTravelVelocitySystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/WorldManager.h"
#include "Core/Event/EventBus.h"

#include "World/Actor/Movement/PreMoveTravelVelocitySystem.h"
#include "World/Actor/Movement/PushableByEntity.h"
#include "World/Actor/Movement/RestitutionSystem.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/SizedActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

class ActorLevelRegistryProbe {
public:
    static ServerActor &addActor(ServerNetworkHandler &owner, std::unique_ptr<ServerActor> actor) {
        return *owner._registerActor(std::move(actor));
    }
};

namespace {
    class TestActor final : public Actor {
    public:
        using Actor::Actor;

        entt::handle entity() const {
            return _entity();
        }

        const char *getIdentifier() const override {
            return "test:actor";
        }
    };

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void membershipFollowsTheActor() {
        Level overworld("registry-test", 1);
        Level nether("registry-test", 1, 0, DimensionType::Nether);
        overworld.setWorldId(1);
        nether.setWorldId(2);
        entt::entity netherEntity = entt::null;
        {
            auto neighbour = std::make_unique<TestActor>(9);
            neighbour->moveToLevel(overworld);
            TestActor actor(10);
            actor.setUniqueId(20);
            const Vector3f position(3.0f, 64.0f, -8.0f);
            const Vector3f motion(0.25f, 0.1f, 0.75f);
            actor.setPosition(position);
            require(!actor.getLevelEntity(), "a detached actor has a registry entity");

            actor.moveToLevel(overworld);
            const entt::handle first = actor.getLevelEntity();
            require(first && first.registry() == &overworld.getActorRegistry()
                            && first.get<ActorOwnerComponent>().mActor == &actor,
                    "the actor did not join the overworld registry");
            actor.moveToLevel(overworld);
            require(actor.getLevelEntity() == first, "reentering the same level replaced the entity");
            auto &state = first.get<StateVectorComponent>();
            const Vector3f *const positionReference = &actor.getPosition();
            const Vector3f *const motionReference = &actor.getMotion();
            require(state.mPosition == position && &state.mPosition == positionReference
                            && &state.mPositionDelta == motionReference,
                    "the accessors did not read the registry's state vector");
            state.mPositionDelta = motion;
            require(actor.getMotion() == motion, "the facade did not resolve its motion through the registry");
            actor.setOnGround(true);
            const Vector3f stuckMultiplier(0.25f, 0.5f, 0.75f);
            // the slowdown breaks the fall
            actor.makeStuckInBlock(stuckMultiplier);
            actor.setHighestPosition(68.0f);
            actor.updateFallDistance();
            first.emplace<HorizontalCollisionFlagComponent>();
            require(actor.hasHorizontalCollision() && first.all_of<OnGroundFlagComponent>()
                            && first.get<FallDistanceComponent>().mFallDistance == 4.0f
                            && first.get<BlockMovementSlowdownMultiplierComponent>().mMultiplier == stuckMultiplier,
                    "the accessors did not use the registry's collision components");
            actor.setHorizontalCollision(false);
            actor.setOnGround(false);
            require(!first.any_of<HorizontalCollisionFlagComponent, OnGroundFlagComponent>() && !actor.isOnGround(),
                    "clearing a collision flag left its component");
            actor.setHorizontalCollision(true);
            actor.setOnGround(true);

            neighbour.reset();
            require(&state.mPosition == &actor.getPosition() && actor.getPosition() == position,
                    "removing another actor relocated this actor's position");

            actor.moveToLevel(nether);
            const entt::const_handle transferred = std::as_const(actor).getLevelEntity();
            require(!first && transferred && transferred.registry() == &nether.getActorRegistry()
                            && transferred.get<ActorOwnerComponent>().mActor == &actor,
                    "the actor was not transferred between registries");
            require(actor.getRuntimeId() == 10 && actor.getUniqueId() == 20
                            && actor.getWorldId() == 2 && actor.getDimension() == DimensionType::Nether,
                    "the transfer changed an external id or selected the wrong dimension");
            require(actor.getPosition() == position && actor.getMotion() == motion
                            && &actor.getPosition() == &transferred.get<StateVectorComponent>().mPosition,
                    "a world change lost the position or motion, or left the accessors on the old entity");
            require(actor.isOnGround() && actor.hasHorizontalCollision() && actor.getFallDistance() == 4.0f,
                    "the transfer lost the collision state");
            actor.setDimension(DimensionType::Overworld);
            Vector3f taken;
            require(actor.getPosition() == position && actor.getMotion() == motion,
                    "leaving the level lost the position or motion");
            require(!transferred && actor.takeStuckMultiplier(taken) && taken == stuckMultiplier
                            && !actor.takeStuckMultiplier(taken)
                            && !actor.entity().all_of<BlockMovementSlowdownMultiplierComponent>(),
                    "the detached actor did not retain and consume its pending stuck multiplier");
            actor.moveToLevel(nether);
            require(actor.isOnGround() && actor.getFallDistance() == 4.0f && !actor.takeStuckMultiplier(taken),
                    "reattachment did not carry the remaining collision state");
            netherEntity = actor.getLevelEntity().entity();
        }
        require(!nether.getActorRegistry().valid(netherEntity), "the actor's entity survived destruction");
    }

    class MetadataActor final : public ServerActor {
    public:
        using ServerActor::ServerActor;

        entt::handle entity() const {
            return _entity();
        }

        void configure(const Vector3f &rotation) {
            setRotation(rotation);
            getFlags().set(ActorFlag::Sprinting, true);
        }
    };

    void metadataFollowsTheActor() {
        Level first("metadata-first", 1);
        MetadataActor actor(10, "test:metadata");
        const Vector3f initial(10.0f, 20.0f, 30.0f);
        actor.configure(initial);
        require(actor.getRotation() == initial && actor.getFlags().get(ActorFlag::Sprinting)
                        && actor.entity().get<ActorDataFlagComponent>().mFlags.get(ActorFlag::Sprinting),
                "the accessors did not write the rotation and flag components");

        actor.moveToLevel(first);
        const auto original = actor.getLevelEntity();
        auto &movement = original.get<StateVectorComponent>();
        auto &rotation = original.get<ActorRotationComponent>();
        auto &head = original.get<ActorHeadRotationComponent>();
        auto &flags = original.get<ActorDataFlagComponent>().mFlags;
        require(rotation.mRotationDegree == Vector2f(initial.x, initial.y) && head.mHeadRot == initial.z
                        && !original.all_of<MobBodyRotationComponent>(),
                "the rotation components did not hold the pitch, yaw and head yaw");
        require(&actor.getFlags() == &flags && flags.get(ActorFlag::Sprinting),
                "the flag accessor did not read the registry's data flag component");

        movement = {Vector3f(1.0f, 64.0f, 1.0f), Vector3f(0.0f, 0.0f, 0.0f)};
        actor.markMovementSynced();
        const Vector3f spun(45.0f, 60.0f, 75.0f);
        rotation.mRotationDegree = Vector2f(spun.x, spun.y);
        head.mHeadRot = spun.z;
        actor.setFireTicks(40);
        require(actor.needsMovementSync(), "changing registry rotation did not mark movement for sync");
        movement = {movement.mPosition, Vector3f(0.25f, 0.0f, 0.0f)};
        require(actor.getRotation() == spun && flags.get(ActorFlag::OnFire) && flags.get(ActorFlag::Sprinting),
                "movement or actor updates did not preserve the registry rotation and flags");
        const Tag saved = actor.saveNbt();
        const auto *angles = saved.get("Rotation");
        require(angles != nullptr && angles->isList() && angles->getList().size() == 2
                        && angles->getList()[0].asFloat() == spun.y && angles->getList()[1].asFloat() == spun.x,
                "the registry rotation changed the saved yaw and pitch format");

        {
            Level second("metadata-second", 1, 0, DimensionType::Nether);
            actor.moveToLevel(second);
            const auto moved = actor.getLevelEntity();
            require(!original && actor.getRotation() == spun
                            && moved.get<ActorHeadRotationComponent>().mHeadRot == spun.z
                            && &actor.getFlags() == &moved.get<ActorDataFlagComponent>().mFlags
                            && actor.getFlags().get(ActorFlag::OnFire) && actor.getFlags().get(ActorFlag::Sprinting),
                    "a world change lost the rotation or the flags, or left the accessors on the old entity");

            actor.setDimension(DimensionType::Overworld);
            require(!moved && actor.getRotation() == spun && actor.getFlags().get(ActorFlag::OnFire)
                            && &actor.getFlags() == &actor.entity().get<ActorDataFlagComponent>().mFlags,
                    "leaving the level lost the rotation or the flags");
            actor.moveToLevel(second);
            const auto reattached = actor.getLevelEntity();
            require(reattached.get<ActorRotationComponent>().mRotationDegree == Vector2f(spun.x, spun.y)
                            && reattached.get<ActorDataFlagComponent>().mFlags.get(ActorFlag::Sprinting),
                    "reattachment lost the rotation or the flags");
        }
        require(!actor.getLevelEntity() && actor.getRotation() == spun && actor.getFlags().get(ActorFlag::OnFire),
                "level teardown lost the rotation or the flags");
    }

    class AttributeEffectActor final : public ServerActor {
    public:
        using ServerActor::ServerActor;

        void configure() {
            getAttributes() = ActorAttributes::createActorDefaults();
        }

        MobEffectManager &effectManager() {
            return mEffects;
        }
    };

    void attributesAndEffectsFollowTheActor() {
        Level first("attributes-first", 1);
        AttributeEffectActor actor(10, "test:attributes");
        auto &effects = actor.effectManager();
        actor.configure();
        Tag data = Tag::ofCompound();
        data.putFloat("MaxHealth", 18.0f);
        data.putFloat("Health", 16.0f);
        actor.loadNbt(data);
        require(actor.getHealth() == 16.0f && actor.getMaxHealth() == 18.0f && &effects == &actor.getEffects()
                        && !actor.getLevelEntity(),
                "detached NBT load did not use the attributes component and the effect manager");

        actor.moveToLevel(first);
        const auto original = actor.getLevelEntity();
        require(&actor.getAttributes() == &original.get<AttributesComponent>().mAttributes
                        && original.get<AttributesComponent>().mAttributes.get("minecraft:health") == 16.0f,
                "the attributes accessor did not read the registry's attributes component");
        require(&effects.getAll() == &original.get<MobEffectsComponent>().mEffects && effects.getAll().empty(),
                "the effect manager did not read the registry's effects component");

        {
            Level second("attributes-second", 1, 0, DimensionType::Nether);
            effects.setEventCallback([&](const MobEffectInstance &entry, MobEffectEvent event) {
                require(event == MobEffectEvent::Add && entry.mId == MobEffectId::Invisibility
                                && actor.hasEffect(entry.mId) && actor.getFlags().get(ActorFlag::Invisible)
                                && effects.consumeAttributesDirty(),
                        "the effect event ran before the effect, metadata and dirty state were applied");
                actor.moveToLevel(second);
            });
            require(actor.addEffect({MobEffectId::Invisibility, 20, 0}), "the actor rejected invisibility");
            effects.setEventCallback({});
            const auto moved = actor.getLevelEntity();
            require(!original && moved && moved.registry() == &second.getActorRegistry()
                            && &actor.getAttributes() == &moved.get<AttributesComponent>().mAttributes
                            && actor.getHealth() == 16.0f && actor.getMaxHealth() == 18.0f
                            && &actor.getEffects() == &effects
                            && &effects.getAll() == &moved.get<MobEffectsComponent>().mEffects
                            && actor.hasEffect(MobEffectId::Invisibility),
                    "transfer from an effect event lost the attributes or the effects");

            // poison hurts on its first tick: the health listener moves the actor in the middle of the effects' tick
            require(actor.addEffect({MobEffectId::Poison, 100, 0}), "the actor rejected poison");
            Actor::setHealthListener([&](Actor &hurt, float, float) {
                if (&hurt == &actor && actor.isIn(second))
                    actor.moveToLevel(first);
            });
            actor.tickEffects();
            Actor::setHealthListener(nullptr);
            const MobEffectInstance *poison = actor.getEffect(MobEffectId::Poison);
            require(actor.isIn(first) && actor.getHealth() == 15.0f && poison != nullptr && poison->mDuration == 99
                            && actor.getEffect(MobEffectId::Invisibility)->mDuration == 19
                            && &effects.getAll() == &actor.getLevelEntity().get<MobEffectsComponent>().mEffects,
                    "a world change during the effects' tick lost or skipped an effect");
            actor.moveToLevel(second);
        }
        require(!actor.getLevelEntity() && &actor.getEffects() == &effects && actor.getHealth() == 15.0f
                        && actor.getMaxHealth() == 18.0f && actor.hasEffect(MobEffectId::Invisibility)
                        && actor.hasEffect(MobEffectId::Poison),
                "level teardown lost attributes or a running effect");
        require(actor.removeEffect(MobEffectId::Invisibility) && !actor.getFlags().get(ActorFlag::Invisible),
                "the detached effect manager could not update its owner");
        actor.getFlags().set(ActorFlag::Invisible, true);
        actor.getFlags().set(ActorFlag::HasGravity, false);
        require(actor.addEffect({MobEffectId::Speed, 20, 0}) && actor.removeEffect(MobEffectId::Speed)
                        && actor.getFlags().get(ActorFlag::Invisible) && !actor.getFlags().get(ActorFlag::HasGravity),
                "an unrelated effect took back what a plugin had set");
        actor.getFlags().set(ActorFlag::Invisible, false);
        actor.getFlags().set(ActorFlag::HasGravity, true);
        actor.moveToLevel(first);
        require(actor.getLevelEntity().get<MobEffectsComponent>().mEffects.size() == 1,
                "reentering a world lost the remaining effect");
    }

    void portalStateFollowsTheActor() {
        Level overworld("portal-state", 1);
        TestActor actor(10);
        require(actor.getPortalCooldown() == 0 && actor.getPortalTicks() == 0 && actor.getLastPortalTick() == -1
                        && actor.entity().get<PortalCooldownDurationComponent>().mCooldown == 0,
                "a new actor had portal progress");
        actor.setPortalCooldown(34);
        actor.setPortalTicks(17);
        actor.setLastPortalTick(9);
        actor.moveToLevel(overworld);
        const auto first = actor.getLevelEntity();
        auto &cooldown = first.get<PortalCooldownDurationComponent>();
        require(cooldown.mCooldown == 34 && actor.getPortalTicks() == 17 && actor.getLastPortalTick() == 9,
                "attach lost the detached portal state");
        cooldown.mCooldown = 20;

        {
            Level nether("portal-state", 1, 0, DimensionType::Nether);
            actor.moveToLevel(nether);
            const auto second = actor.getLevelEntity();
            require(!first && second.get<PortalCooldownDurationComponent>().mCooldown == 20
                            && actor.getPortalCooldown() == 20 && actor.getPortalTicks() == 17,
                    "a world change lost or reset the portal state");
            actor.setPortalTicks(0);
            actor.setLastPortalTick(11);
        }

        require(!actor.getLevelEntity() && actor.getPortalTicks() == 0 && actor.getPortalCooldown() == 20
                        && actor.getLastPortalTick() == 11
                        && actor.entity().get<PortalCooldownDurationComponent>().mCooldown == 20,
                "detaching from a destroyed level lost portal progress");
    }

    void tagsKeepTheirOrderAcrossTransferAndSave() {
        Level overworld("actor-tags", 1);
        Level nether("actor-tags", 1, 0, DimensionType::Nether);
        using ActorTags = TagsComponent<IDType<LevelTagSetIDType>>;
        TestActor actor(10);
        Tag legacy = Tag::ofCompound();
        Tag list = Tag::ofList(Tag::Type::String);
        list.addToList(Tag::ofString("first"));
        list.addToList(Tag::ofString("second"));
        list.addToList(Tag::ofString("first"));
        list.addToList(Tag::ofString(""));
        legacy.put("Tags", list);
        actor.loadTags(legacy);
        require(actor.getTags() == std::vector<std::string>{"first", "second"}
                        && actor.entity().get<ActorTags>().mTags == actor.getTags(),
                "loading tags altered their order or kept duplicates");

        actor.moveToLevel(overworld);
        const auto source = actor.getLevelEntity();
        require(&source.get<ActorTags>().mTags == &actor.getTags() && actor.addTag("added"),
                "the first registry lost the actor's tag list");
        actor.moveToLevel(nether);
        const auto moved = actor.getLevelEntity();
        require(!source && &moved.get<ActorTags>().mTags == &actor.getTags()
                        && moved.get<ActorTags>().mTags == std::vector<std::string>{"first", "second", "added"}
                        && actor.removeTag("first") && actor.hasTag("added"),
                "a world change lost the actor's tags or their order");

        Tag saved = Tag::ofCompound();
        actor.saveTags(saved);
        const Tag *stored = saved.get("Tags");
        require(stored != nullptr && stored->isList() && stored->getList().size() == 2
                        && stored->getList()[0].asString() == "second" && stored->getList()[1].asString() == "added",
                "saving the transferred tags lost their previous NBT representation");
        actor.setDimension(DimensionType::Overworld);
        actor.loadTags(Tag::ofCompound());
        require(!actor.getLevelEntity() && actor.getTags().empty()
                        && &actor.getTags() == &actor.entity().get<ActorTags>().mTags,
                "a detached tag reload left stale entries");
    }

    void combatStateFollowsTheActor() {
        Level first("combat-first", 1);
        TestActor actor(10);
        actor.getAttributes() = ActorAttributes::createActorDefaults();
        actor.setNoDamageTicks(7);
        actor.setLastDamageAmount(4.0f);
        actor.setFireTicks(40);
        actor.grantSpawnInvulnerability();
        actor.markInFreezingBlock(90);
        actor.setHandledBySculkCatalyst();
        actor.setKnockbackOverride(0.75f, 0.25f);

        const entt::handle outside = actor.entity();
        require(outside.get<OnFireComponent>().mFireTicks == 40 && outside.get<MobHurtTimeComponent>().mHurtTime == 7
                        && outside.all_of<WasHandledBySculkCatalystFlagComponent>()
                        && !outside.all_of<IsDeadFlagComponent>(),
                "the combat accessors did not write the components outside any world");

        actor.moveToLevel(first);
        const auto original = actor.getLevelEntity();
        require(original.get<OnFireComponent>().mFireTicks == 40 && original.get<MobHurtTimeComponent>().mHurtTime == 7
                        && original.all_of<WasHandledBySculkCatalystFlagComponent>() && actor.getNoDamageTicks() == 7
                        && actor.getLastDamageAmount() == 4.0f && actor.touchedFreezingBlock(90),
                "attachment did not carry the combat components and the actor's combat state");

        actor.knockBack(1.0f, 0.0f);
        const Vector3f pushed = actor.getMotion();
        require(pushed.x == 0.75f && pushed.y == 0.25f, "the knockback override was lost at attachment");
        {
            Level second("combat-second", 1, 0, DimensionType::Nether);
            actor.moveToLevel(second);
            require(!original && actor.getLevelEntity().get<OnFireComponent>().mFireTicks == 40
                            && actor.getLevelEntity().all_of<WasHandledBySculkCatalystFlagComponent>(),
                    "a world change lost the fire or the sculk catalyst marker");
            actor.knockBack(0.0f, 1.0f);
            require(actor.getMotion() == pushed, "transfer allowed a consumed knockback override to be used twice");
            actor.tickCombat(2);
            actor.tickSpawnInvulnerability();
            require(actor.getNoDamageTicks() == 5 && actor.getLastDamageAmount() == 4.0f
                            && actor.getLevelEntity().get<MobHurtTimeComponent>().mHurtTime == 5
                            && actor.isSpawnInvulnerable() && actor.isOnFire(),
                    "combat and spawn immunity did not advance independently of fire");
            actor.knockBack(1.0f, 0.0f);
            require(actor.getMotion() != pushed, "tickCombat did not forget the knockback override");
            actor.setMotion(Vector3f());
            actor.setKnockbackOverride(0.0f, 0.5f);
            actor.knockBack(1.0f, 0.0f);
            require(actor.getMotion().x == 0.0f && actor.getMotion().y == 0.5f,
                    "a vertical override used the horizontal strength");
            actor.clearKnockbackOverride();
            actor.setMotion(pushed);
        }

        require(!actor.getLevelEntity() && actor.touchedFreezingBlock(90) && actor.isHandledBySculkCatalyst()
                        && actor.getFireTicks() == 40,
                "level teardown lost the detached combat state");
        actor.setDead(true);
        require(actor.isDead() && actor.isAlive() && actor.entity().all_of<IsDeadFlagComponent>(),
                "setting the death marker changed health-based alive semantics");
        actor.tickCombat(5);
        require(actor.getNoDamageTicks() == 0 && actor.getLastDamageAmount() == 0.0f,
                "detached combat did not clear last damage when immunity ended");
        actor.kill();
        require(actor.isDead() && !actor.isAlive() && !actor.isOnFire() && actor.getFireTicks() == 0
                        && actor.getNoDamageTicks() == 0 && !actor.entity().all_of<OnFireComponent>(),
                "killing a detached actor did not clear its health, fire and hurt time");
        actor.setDead(false);
        require(!actor.isDead() && !actor.entity().all_of<IsDeadFlagComponent>(), "clearing death left its flag");
    }

    template <typename Kind>
    class KindActor final : public Actor {
    public:
        KindActor() : Actor(13) {
            _addKind<Kind>();
        }

        const char *getIdentifier() const override {
            return "test:actor";
        }
    };

    template <typename Kind>
    void kindTagFollowsTheActor() {
        Level first("registry-first", 1);
        Level second("registry-second", 1);
        TestActor untagged(14);
        untagged.moveToLevel(first);
        entt::entity secondEntity = entt::null;
        {
            KindActor<Kind> tagged;
            require(tagged.template hasKind<Kind>() && !tagged.getLevelEntity(), "a detached actor lost its kind");

            tagged.moveToLevel(first);
            const entt::handle original = tagged.getLevelEntity();
            require(original.all_of<Kind>(), "the kind tag was missing after attachment");
            require(!untagged.getLevelEntity().all_of<Kind>(), "an unrelated actor acquired the kind tag");

            tagged.moveToLevel(second);
            require(!first.getActorRegistry().all_of<Kind>(original.entity()), "the source kept the transferred tag");

            const entt::handle transferred = tagged.getLevelEntity();
            require(transferred.registry() == &second.getActorRegistry() && transferred.all_of<Kind>(),
                    "the destination did not receive the kind tag");
            tagged.setDimension(DimensionType::Nether);
            require(!tagged.getLevelEntity() && tagged.template hasKind<Kind>(), "detaching lost the actor's kind");
            require(!second.getActorRegistry().all_of<Kind>(transferred.entity()), "the tag survived detachment");

            tagged.moveToLevel(second);
            const entt::handle reattached = tagged.getLevelEntity();
            require(reattached.all_of<Kind>(), "reattachment did not restore the kind tag");
            secondEntity = reattached.entity();
        }
        require(!second.getActorRegistry().all_of<Kind>(secondEntity), "the tag survived actor destruction");
    }

    void rideStateFollowsTheActor() {
        Level first("ride-first", 1);
        ServerActor actor(10, "test:ride");
        actor.getAttributes() = ActorAttributes::createActorDefaults();
        actor.setUniqueId(60);
        actor._setVehicleId(71);
        actor._addPassenger(75);
        actor._addPassenger(73);
        require(actor.getVehicleId() == 71 && actor.getPassengers() == std::vector<int64_t>{75, 73},
                "the ride accessors lost the vehicle or the passengers outside any world");

        actor.moveToLevel(first);
        const auto source = actor.getLevelEntity();
        require(source.get<PassengerComponent>().mVehicleId == 71
                        && &source.get<VehicleComponent>().mPassengers == &actor.getPassengers()
                        && actor.getPassengers() == std::vector<int64_t>{75, 73},
                "entering a world did not carry the passenger and vehicle components");
        source.get<VehicleComponent>().mPassengers.push_back(72);
        actor._removePassenger(73);

        {
            Level second("ride-second", 1, 0, DimensionType::Nether);
            actor.moveToLevel(second);
            const auto destination = actor.getLevelEntity();
            require(!source && destination.get<PassengerComponent>().mVehicleId == 71 && actor.getUniqueId() == 60
                            && actor.getRuntimeId() == 10 && actor.getVehicleId() == 71,
                    "a world change lost the vehicle or changed the actor's identity");
            require(&actor.getPassengers() == &destination.get<VehicleComponent>().mPassengers
                            && actor.getPassengers() == std::vector<int64_t>{75, 72},
                    "a world change changed the passenger order or left the accessor on the old entity");

            const Tag saved = actor.saveNbt();
            const Tag *links = saved.get("LinksTag");
            require(links != nullptr && links->isList() && links->getList().size() == 2
                            && links->getList()[0].getInt("linkID", -1) == 0
                            && links->getList()[1].getInt("linkID", -1) == 1,
                    "the ride components changed the saved seat indexes");
            ServerActor restored(11, "test:ride");
            restored.getAttributes() = ActorAttributes::createActorDefaults();
            restored.loadNbt(saved);
            require(restored.getPendingPassengers() == actor.getPassengers() && !restored.hasPassengers()
                            && !restored.isRiding(),
                    "loading no longer staged the saved passenger links in order");
        }

        require(!actor.getLevelEntity() && actor.isRiding() && actor.hasPassengers()
                        && actor.getPassengers() == std::vector<int64_t>{75, 72},
                "level teardown lost the detached ride state");
        actor._removePassenger(75);
        actor._removePassenger(72);
        require(!actor.hasPassengers(), "removing every passenger left some");
        actor._addPassenger(74);
        actor._setVehicleId(0);
        actor._clearPassengers();
        actor.moveToLevel(first);
        require(!actor.isRiding() && !actor.hasPassengers()
                        && !actor.getLevelEntity().any_of<PassengerComponent, VehicleComponent>(),
                "dismounting and clearing the passengers left their components");

        ServerPlayer player(NetworkIdentifier("ride-push", 61), 61);
        player.moveToLevel(first);
        const auto playerEntity = player.getLevelEntity();
        playerEntity.emplace<PushActorsRequestComponent>(1, player.getPosition());
        player._setVehicleId(0);
        require(playerEntity.all_of<PushActorsRequestComponent>(), "a no-op ride update invalidated the pending push");
        player._setVehicleId(actor.getUniqueId());
        require(!playerEntity.all_of<PushActorsRequestComponent>()
                        && playerEntity.get<PassengerComponent>().mVehicleId == actor.getUniqueId(),
                "a changed ride link kept its pending player push");
    }

    struct RejectDimensions {
        entt::handle mCandidate;

        void reject(entt::registry &registry, entt::entity entity) {
            mCandidate = entt::handle(registry, entity);
            throw std::runtime_error("transfer failed");
        }
    };

    void failedTransferKeepsSource() {
        Level first("transfer-source", 1);
        Level second("transfer-destination", 1, 0, DimensionType::Nether);
        TestActor actor(10);
        actor.moveToLevel(first);
        const Vector3f position(2.0f, 64.0f, 3.0f);
        const Vector3f motion(0.25f, -0.5f, 0.75f);
        actor.setPosition(position);
        actor.setMotion(motion);
        const auto *const positionReference = &actor.getPosition();
        const auto *const motionReference = &actor.getMotion();
        actor.getFlags().set(ActorFlag::Sprinting, true);
        actor.setNoDamageTicks(5);
        actor._setVehicleId(41);
        actor._addPassenger(42);
        const auto *const flagsReference = &actor.getFlags();
        const auto *const attributesReference = &actor.getAttributes();
        const auto *const effectsReference = &actor.getEffects();
        const auto source = actor.getLevelEntity();
        const auto *const passengersReference = &actor.getPassengers();

        RejectDimensions probe;
        const entt::scoped_connection listener{
            second.getActorRegistry().on_construct<AABBShapeComponent>().connect<&RejectDimensions::reject>(probe)};
        bool failed = false;
        try {
            actor.moveToLevel(second);
        } catch (const std::runtime_error &) {
            failed = true;
        }
        require(failed && source && actor.getLevelEntity() == source, "transfer failure lost the source entity");
        require(probe.mCandidate.registry() == &second.getActorRegistry() && !probe.mCandidate,
                "transfer failure leaked the candidate entity");
        require(actor.getDimension() == DimensionType::Overworld && actor.getPosition() == position
                        && actor.getMotion() == motion && &actor.getPosition() == positionReference
                        && &actor.getMotion() == motionReference,
                "transfer failure changed or invalidated the movement state");
        require(&actor.getFlags() == flagsReference && flagsReference->get(ActorFlag::Sprinting),
                "transfer failure invalidated metadata");
        require(actor.getNoDamageTicks() == 5, "transfer failure lost the combat state");
        require(source.get<PassengerComponent>().mVehicleId == 41 && actor.getVehicleId() == 41
                        && &actor.getPassengers() == passengersReference
                        && source.get<VehicleComponent>().mPassengers == std::vector<int64_t>{42},
                "transfer failure invalidated ride state");
        require(&source.get<AttributesComponent>().mAttributes == attributesReference
                        && &source.get<MobEffectsComponent>().mEffects == &actor.getEffects().getAll()
                        && &actor.getAttributes() == attributesReference && &actor.getEffects() == effectsReference,
                "transfer failure invalidated attributes or effects");
    }

    void serverActorLifetimeFollowsTheActor() {
        struct TickLog {
            std::vector<std::pair<int32_t, int32_t>> mLiving;
            std::vector<std::pair<int32_t, int32_t>> mDying;
        };

        class LifetimeProbe final : public ServerActor {
        public:
            LifetimeProbe(int64_t id, TickLog &log) : ServerActor(id, "test:lifetime"), mLog(log) {}

            entt::handle entity() const {
                return _entity();
            }

            bool isDrawnByPlugin() const override {
                return true;
            }

            int32_t getDeathDuration() const override {
                return 2;
            }

            void tick(ServerNetworkHandler &) override {
                mLog.mLiving.emplace_back(getLifetimeTicks(), getLimitedLifeTicks());
            }

            void tickDeath(ServerNetworkHandler &) override {
                mLog.mDying.emplace_back(getLifetimeTicks(), getDeathTicks());
            }

        private:
            TickLog &mLog;
        };

        TickLog log;
        ServerNetworkHandler owner("actor lifetime", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto limited = std::make_unique<LifetimeProbe>(65, log);
        require(limited->getLifetimeTicks() == 0 && limited->getDeathTicks() == 0
                        && limited->getLimitedLifeTicks() == -1 && !limited->tickLimitedLife()
                        && !limited->entity().any_of<ActorLimitedLifetimeComponent, DeathTickingComponent>(),
                "a detached server actor lost its lifetime defaults");
        limited->addLifetimeTick();
        limited->addDeathTick();
        limited->setLimitedLife(2);
        limited->moveToLevel(level);
        const auto initial = limited->getLevelEntity();
        require(limited->getLifetimeTicks() == 1 && initial.get<ActorLimitedLifetimeComponent>().mTicksLeft == 2
                        && initial.get<DeathTickingComponent>().mDeathTicks == 1,
                "the components missed the detached lifetime counters");

        {
            Level temporary("lifetime transfer", 1, 0, DimensionType::Nether);
            {
                RejectDimensions reject;
                const entt::scoped_connection listener{
                    temporary.getActorRegistry().on_construct<AABBShapeComponent>()
                            .connect<&RejectDimensions::reject>(reject)};
                bool failed = false;
                try {
                    limited->moveToLevel(temporary);
                } catch (const std::runtime_error &) {
                    failed = true;
                }
                require(failed && !reject.mCandidate && limited->getLevelEntity() == initial
                                && initial.get<ActorLimitedLifetimeComponent>().mTicksLeft == 2,
                        "a failed transfer discarded the source lifetime");
            }
            limited->moveToLevel(temporary);
            const auto moved = limited->getLevelEntity();
            require(moved.get<ActorLimitedLifetimeComponent>().mTicksLeft == 2
                            && moved.get<DeathTickingComponent>().mDeathTicks == 1 && limited->getLifetimeTicks() == 1,
                    "a world change lost the lifetime counters");
        }
        require(!limited->getLevelEntity() && limited->getLifetimeTicks() == 1
                        && limited->getLimitedLifeTicks() == 2 && limited->getDeathTicks() == 1,
                "level teardown discarded the lifetime counters");
        limited->moveToLevel(level);
        require(limited->getLevelEntity().get<ActorLimitedLifetimeComponent>().mTicksLeft == 2,
                "reattachment lost the limited life");
        limited->setLimitedLife(-1);
        require(limited->getLimitedLifeTicks() == -1
                        && !limited->getLevelEntity().all_of<ActorLimitedLifetimeComponent>(),
                "clearing the limited life left its component");
        limited->setLimitedLife(2);

        ServerActor restored(67, "test:lifetime");
        restored.loadNbt(limited->saveNbt());
        require(restored.getLifetimeTicks() == 0 && restored.getLimitedLifeTicks() == -1
                        && restored.getDeathTicks() == 0,
                "transient server actor lifetime persisted in NBT");

        auto dying = std::make_unique<LifetimeProbe>(66, log);
        dying->setDead(true);
        dying->moveToLevel(level);
        const int64_t limitedId = ActorLevelRegistryProbe::addActor(owner, std::move(limited)).getUniqueId();
        const int64_t dyingId = ActorLevelRegistryProbe::addActor(owner, std::move(dying)).getUniqueId();

        owner.tickActors();
        require(owner.getActor(limitedId) != nullptr && owner.getActor(dyingId) != nullptr,
                "lifetime cleanup ran a tick early");
        owner.tickActors();
        require(owner.getActor(limitedId) == nullptr && owner.getActor(dyingId) == nullptr
                        && log.mLiving == std::vector<std::pair<int32_t, int32_t>>{{2, 1}}
                        && log.mDying == std::vector<std::pair<int32_t, int32_t>>{{1, 1}, {2, 2}},
                "limited life or death advanced at the wrong point in the cleanup tick");
    }

    void dimensionsFollowTheActor() {
        Level first("dimensions-first", 1);
        Level second("dimensions-second", 1, 0, DimensionType::Nether);
        SlimeActor slime(15, SlimeActor::IDENTIFIER);
        slime.setSizeVariant(SlimeActor::SMALL_SIZE);
        const ActorSize small = SlimeActor::getSizeForVariant(SlimeActor::SMALL_SIZE);
        const ActorSize large = SlimeActor::getSizeForVariant(SlimeActor::LARGE_SIZE);
        require(slime.getSize().mWidth == small.mWidth, "the detached slime lost its size variant");

        slime.moveToLevel(first);
        const entt::handle original = slime.getLevelEntity();
        require(original.get<AABBShapeComponent>().mSize.mWidth == small.mWidth,
                "attachment did not seed the dimensions");
        slime.setSizeVariant(SlimeActor::LARGE_SIZE);
        require(original.get<AABBShapeComponent>().mSize.mHeight == large.mHeight,
                "changing a slime variant did not update the component");
        slime.setPosition(Vector3f(0.0f, 0.0f, 0.0f));
        slime.setCollisionScale(0.5f);
        const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(slime);
        require(box.mMaxX - box.mMinX == large.mWidth * 0.5f && slime.getSize().mWidth == large.mWidth,
                "collision scale changed the nominal dimensions");

        slime.moveToLevel(second);
        require(!first.getActorRegistry().all_of<AABBShapeComponent>(original.entity())
                        && slime.getLevelEntity().get<AABBShapeComponent>().mSize.mWidth == large.mWidth,
                "the dimensions did not transfer to the destination");
        slime.setDimension(DimensionType::Overworld);
        require(!slime.getLevelEntity() && slime.getSize().mWidth == large.mWidth,
                "detachment lost the nominal dimensions");

        SizedActor projectile(16, "test:sized", {0.25f, 0.5f}, true);
        projectile.moveToLevel(first);
        projectile.getLevelEntity().get<AABBShapeComponent>().mSize = {0.5f, 0.75f};
        projectile.moveToLevel(second);
        require(projectile.getSize().mHeight == 0.75f, "the facade ignored the transferred component value");
    }

    void paintingDimensionsFollowTheMotive() {
        Level level("painting-dimensions", 1);
        PaintingActor painting(17, PaintingActor::IDENTIFIER);
        painting.setPosition(Vector3f(0.0f, 0.0f, 0.0f));
        painting.moveToLevel(level);
        Tag data = Tag::ofCompound();
        data.putString("Motif", "Fighters");
        data.putByte("Direction", 1);
        painting.loadNbt(data);
        const ActorSize size = painting.getLevelEntity().get<AABBShapeComponent>().mSize;
        require(size.mWidth == 4.0f && size.mHeight == 2.0f, "loading a motive did not update its nominal size");
        const AxisAlignedBB box = painting.getPaintingBounds();
        require(box.mMaxX - box.mMinX == 0.0625f && box.mMaxZ - box.mMinZ == 3.9375f,
                "nominal dimensions replaced the oriented painting bounds");
        const Tag saved = painting.saveNbt();
        require(saved.getString("Motif") == "Fighters" && saved.getByte("Direction") == 1,
                "the painting lost its save format");
    }

    class PushReceiver final : public ServerActor {
    public:
        PushReceiver() : ServerActor(30, "test:push_receiver") {}

        void onPushedBy(ServerNetworkHandler &owner, int64_t pusher) override {
            mPushers.push_back(pusher);
            if (mPushers.size() == 1 && mEraseOnFirst != 0)
                owner.removeActor(mEraseOnFirst);
        }

        std::vector<int64_t> mPushers;
        int64_t mEraseOnFirst = 0;
    };

    void pushUsesLiveLevelState() {
        ServerNetworkHandler owner("push-registry", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        Level foreign("push-foreign", 1);
        foreign.setWorldId(level.getWorldId());
        PushReceiver receiver;
        receiver.setPosition(Vector3f(0.0f, 64.0f, 0.0f));

        const auto addPusher = [&](int64_t id, const Vector3f &position) -> ServerActor & {
            auto actor = std::make_unique<ServerActor>(id, "test:pusher");
            actor->getAttributes() = ActorAttributes::createActorDefaults();
            actor->setPosition(position);
            return *owner.getActors().emplace(id, std::move(actor)).first->second;
        };
        ServerActor &left = addPusher(31, Vector3f(-0.2f, 64.0f, 0.0f));
        ServerActor &right = addPusher(32, Vector3f(0.1f, 64.0f, 0.0f));
        const Vector3f noMotion(0.0f, 0.0f, 0.0f);
        const Vector3f detached = ActorPushSystem::computePush(owner, receiver, noMotion);
        const auto order = receiver.mPushers;
        require(order.size() == 2 && detached.x < 0.0f, "the detached push fixture did not produce both contacts");

        receiver.moveToLevel(level);
        left.moveToLevel(level);
        right.moveToLevel(level);
        receiver.mPushers.clear();
        const auto attached = ActorPushSystem::computePush(owner, receiver, noMotion);
        require(attached == detached && receiver.mPushers == order, "attached push changed force or callback order");

        right.moveToLevel(foreign);
        receiver.mPushers.clear();
        const auto foreignPush = ActorPushSystem::computePush(owner, receiver, noMotion);
        require(foreignPush.x > 0.0f && receiver.mPushers == std::vector<int64_t>{left.getUniqueId()},
                "push included a candidate from another registry with the same logical level ids");
        right.moveToLevel(level);

        auto &state = right.getLevelEntity().get<StateVectorComponent>();
        state.mPosition.x = 2.0f;
        receiver.mPushers.clear();
        const auto moved = ActorPushSystem::computePush(owner, receiver, noMotion);
        require(moved == foreignPush && receiver.mPushers == std::vector<int64_t>{left.getUniqueId()},
                "push used the indexed position instead of the current level state");

        state.mPosition.x = 0.1f;
        receiver.mPushers.clear();
        receiver.mEraseOnFirst = order.back();
        const auto removed = ActorPushSystem::computePush(owner, receiver, noMotion);
        require(removed == detached && receiver.mPushers == order && !owner.getActors().contains(order.back()),
                "removal in the first callback changed the queued contacts");
    }

    class GravityActor final : public ServerActor {
    public:
        GravityActor() : ServerActor(40, "test:gravity") {}

        PhysicsComponent getPhysics() const override {
            PhysicsComponent physics;
            physics.mGravity = 0.125f;
            physics.mGravityAfterMove = mGravityAfterMove;
            physics.mHasCollision = false;
            physics.mPushable = mDestination != nullptr;
            return physics;
        }

        void onPushedBy(ServerNetworkHandler &, int64_t) override {
            mMotionDuringPush = getMotion();
            moveToLevel(*mDestination);
        }

        bool mGravityAfterMove = false;
        Level *mDestination = nullptr;
        Vector3f mMotionDuringPush;
    };

    void velocityStaysInMovementOrder() {
        ServerNetworkHandler owner("gravity-registry", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        GravityActor actor;
        const Vector3f start(0.0f, 64.0f, 0.0f);
        const Vector3f upward(0.0f, 0.5f, 0.0f);
        const float afterGravity = (upward.y - actor.getPhysics().mGravity) * PreMoveTravelVelocitySystem::AIR_FRICTION;
        actor.setPosition(start);
        actor.setMotion(upward);
        ActorMovementSystem::tick(owner, actor);
        require(actor.getPosition().y == start.y + afterGravity && actor.getMotion().y == afterGravity,
                "detached actors must apply pre-move gravity and drag before displacement");

        actor.moveToLevel(level);
        auto &state = actor.getLevelEntity().get<StateVectorComponent>();
        state = {start, upward};
        ActorMovementSystem::tick(owner, actor);
        require(state.mPosition.y == start.y + afterGravity && state.mPositionDelta.y == afterGravity,
                "attached actors must use and commit the same pre-move state");

        actor.mGravityAfterMove = true;
        state = {start, upward};
        ActorMovementSystem::tick(owner, actor);
        require(state.mPosition.y == start.y + upward.y && state.mPositionDelta.y == afterGravity,
                "post-move gravity must affect velocity only after displacement");

        state = {start, upward};
        actor.makeStuckInBlock(Vector3f(1.0f, 0.5f, 1.0f));
        ActorMovementSystem::tick(owner, actor);
        require(state.mPosition.y == start.y + 0.25f && state.mPositionDelta == Vector3f(0.0f, 0.0f, 0.0f),
                "the stuck multiplier must affect the move before motion is reset");
    }

    void pushTransferCommitsToDestination() {
        ServerNetworkHandler owner("gravity-transfer", "", 1);
        Level &source = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        Level destination("gravity-destination", 1);
        destination.setWorldId(source.getWorldId());
        GravityActor actor;
        actor.moveToLevel(source);
        actor.mDestination = &destination;
        actor.setPosition(Vector3f(0.0f, 64.0f, 0.0f));
        const Vector3f upward(0.0f, 0.5f, 0.0f);
        actor.setMotion(upward);
        const auto old = actor.getLevelEntity();

        auto pusher = std::make_unique<ServerActor>(41, "test:gravity_pusher");
        pusher->getAttributes() = ActorAttributes::createActorDefaults();
        pusher->moveToLevel(source);
        pusher->setPosition(Vector3f(0.1f, 64.0f, 0.0f));
        owner.getActors().emplace(41, std::move(pusher));

        ActorMovementSystem::tick(owner, actor);
        const auto moved = actor.getLevelEntity();
        require(!old && moved.registry() == &destination.getActorRegistry() && actor.mMotionDuringPush == upward,
                "the callback must see the committed input motion before it transfers the actor");
        const auto &state = moved.get<StateVectorComponent>();
        const float afterGravity = (upward.y - actor.getPhysics().mGravity) * PreMoveTravelVelocitySystem::AIR_FRICTION;
        require(state.mPosition.y == 64.0f + afterGravity && state.mPositionDelta.y == afterGravity,
                "the pending move must commit to the destination after the callback");
    }

    void defaultPushUsesAnInclusiveHorizontalThreshold() {
        const float minimum = 0.1f;
        require(!PushableByEntity::defaultImpulse(std::nextafter(minimum, 0.0f), 0.05f, 0.0f),
                "ordinary push accepted a pair below the minimum horizontal separation");
        const auto boundary = PushableByEntity::defaultImpulse(minimum, 0.05f, 0.0f);
        require(boundary && std::fabs(boundary->x - 0.015811388f) < 0.000001f
                         && std::fabs(boundary->z - 0.007905694f) < 0.000001f && boundary->y == 0.0f,
                "ordinary push did not accept the minimum separation or changed the vector's direction");

        const auto distant = PushableByEntity::defaultImpulse(4.0f, -1.0f, 0.5f);
        require(distant && distant->x == 0.025f && distant->z == -0.00625f && distant->y == 0.0f,
                "ordinary push did not apply distance falloff and push-through");
    }

    class MovingPushMob final : public CowActor {
    public:
        struct Contact {
            int64_t mReceiver;
            int64_t mPusher;
            Vector3f mPosition;
            Vector3f mMotion;
            Vector3f mPusherMotion;
        };

        struct Observations {
            int mFinished = 0;
            std::vector<Contact> mContacts;
            int mFinishedBeforeFirstContact = -1;
            Vector3f mPositionDuringPush;
            Vector3f mMotionDuringPush;
        };

        MovingPushMob(int64_t id, Observations &observations)
                : CowActor(id, "test:moving_push"), mObservations(observations) {
            getAttributes() = ActorAttributes::createActorDefaults();
        }

        ActorSize getSize() const override {
            return nominalSizeOr({0.5f, 1.3f});
        }

        PhysicsComponent getPhysics() const override {
            PhysicsComponent physics;
            physics.mHasGravity = false;
            physics.mHasCollision = mCollides;
            physics.mPushable = mReceivesPushes;
            return physics;
        }

        void tick(ServerNetworkHandler &owner) override {
            owner.getWidestActorHalfWidth();
            ActorMovementSystem::tick(owner, *this);
            ++mObservations.mFinished;
        }

        void onPushedBy(ServerNetworkHandler &owner, int64_t pusher) override {
            const Actor *other = owner.getEntity(pusher);
            mObservations.mContacts.push_back({getUniqueId(), pusher, getPosition(), getMotion(),
                other == nullptr ? Vector3f(0.0f, 0.0f, 0.0f) : other->getMotion()});
            if (mObservations.mContacts.size() == 1) {
                mObservations.mFinishedBeforeFirstContact = mObservations.mFinished;
                mObservations.mPositionDuringPush = getPosition();
                mObservations.mMotionDuringPush = getMotion();
            }
            if (mDestination != nullptr)
                moveToLevel(*mDestination);
            if (mRemoveSelf)
                owner.removeActor(getUniqueId());
        }

        Observations &mObservations;
        Level *mDestination = nullptr;
        bool mCollides = false;
        bool mReceivesPushes = true;
        bool mRemoveSelf = false;
    };

    MovingPushMob &addMovingPushMob(ServerNetworkHandler &owner, Level &level, int64_t id, float x,
                                   MovingPushMob::Observations &observations) {
        auto mob = std::make_unique<MovingPushMob>(id, observations);
        mob->setPosition(Vector3f(x, 64.0f, 0.5f));
        mob->moveToLevel(level);
        return static_cast<MovingPushMob &>(*owner.getActors().emplace(id, std::move(mob)).first->second);
    }

    void mobPushUsesFinalPositionsAndVelocities() {
        MovingPushMob::Observations observations;
        ServerNetworkHandler owner("post-move-push", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto &receiver = addMovingPushMob(owner, level, 71, 15.5f, observations);
        auto &pusher = addMovingPushMob(owner, level, 72, 35.1f, observations);
        pusher.mReceivesPushes = false;
        receiver.setMotion(Vector3f(0.25f, 0.0f, 0.0f));
        pusher.setMotion(Vector3f(-19.0f, 0.0f, 0.0f));

        owner.tickActors();
        const float travel = 0.25f;
        const float kept = travel * MobMovementFrictionSystem::factor(1.0f, 1.0f, 1.0f);
        require(observations.mFinishedBeforeFirstContact == 2 && observations.mContacts.size() == 2,
                "normal push missed a pusher that crossed chunks or fired before the move pass finished");
        const auto &contact = observations.mContacts.back();
        require(contact.mReceiver == 71 && receiver.getPosition() == contact.mPosition
                        && std::fabs(receiver.getPosition().x - (15.5f + travel)) < 0.00001f,
                "the post-move push changed displacement on the movement tick");
        const float gap = pusher.getPosition().x - receiver.getPosition().x;
        const float impulse = std::sqrt(gap) * 0.05f;
        const auto motion = receiver.getMotion();
        require(contact.mMotion == motion && std::fabs(motion.x - (kept - impulse)) < 0.00001f
                        && motion.z == 0.0f,
                "normal push did not add its horizontal impulse to the finalized velocity");
    }

    void mobPushSeesTheClippedBox() {
        MovingPushMob::Observations observations;
        ServerNetworkHandler owner("post-move-push-wall", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        level.setBlockState(1, 64, 0, BlockState("minecraft:stone"));
        level.setBlockState(1, 65, 0, BlockState("minecraft:stone"));
        auto &receiver = addMovingPushMob(owner, level, 78, 0.5f, observations);
        receiver.mCollides = true;
        receiver.setMotion(Vector3f(2.0f, 0.0f, 0.0f));
        addMovingPushMob(owner, level, 79, 2.5f, observations).mReceivesPushes = false;

        owner.tickActors();
        require(receiver.hasHorizontalCollision() && receiver.getPosition().x < 1.0f
                        && receiver.getMotion().x == 0.0f && observations.mContacts.empty(),
                "a wall-clipped move still pushed against the projected box beyond the wall");
    }

    void mobPushRechecksMembershipAfterCallbacks() {
        for (const bool remove: {false, true}) {
            MovingPushMob::Observations observations;
            ServerNetworkHandler owner("post-move-push-mutation", "", 1);
            World &world = owner.getWorlds().getDefault();
            Level &level = world.getOverworld();
            auto &receiver = addMovingPushMob(owner, level, 73, 1.0f, observations);
            addMovingPushMob(owner, level, 74, 0.7f, observations).mReceivesPushes = false;
            addMovingPushMob(owner, level, 75, 1.2f, observations).mReceivesPushes = false;
            if (remove)
                receiver.mRemoveSelf = true;
            else
                receiver.mDestination = &world.getLevel(DimensionType::Nether);

            owner.tickActors();
            require(observations.mContacts.size() == 2 && observations.mFinishedBeforeFirstContact == 3,
                    "an invalidated initiator still got a second source-level callback");
            if (remove) {
                require(owner.getActor(73) == nullptr, "a push callback failed to remove its receiver");
            } else {
                require(receiver.getDimension() == DimensionType::Nether
                                && receiver.getMotion() == observations.mContacts.back().mMotion
                                && receiver.getMotion() != Vector3f(0.0f, 0.0f, 0.0f),
                        "the transfer changed an impulse the receiver already had");
            }
        }
    }

    void mobPushSkipsReciprocalWhenTheReceiverLeaves() {
        for (const bool remove: {false, true}) {
            MovingPushMob::Observations observations;
            ServerNetworkHandler owner("post-move-push-reciprocal-mutation", "", 1);
            World &world = owner.getWorlds().getDefault();
            Level &level = world.getOverworld();
            auto &initiator = addMovingPushMob(owner, level, 80, 0.5f, observations);
            auto &receiver = addMovingPushMob(owner, level, 81, 0.75f, observations);
            receiver.mReceivesPushes = false;
            if (remove)
                receiver.mRemoveSelf = true;
            else
                receiver.mDestination = &world.getLevel(DimensionType::Nether);

            owner.tickActors();
            require(observations.mContacts.size() == 1 && observations.mContacts.front().mReceiver == 81
                            && std::fabs(observations.mContacts.front().mMotion.x - 0.025f) < 0.000001f
                            && initiator.getMotion() == Vector3f(0.0f, 0.0f, 0.0f),
                    "the reciprocal side ran after the receiving mob left");
        }
    }

    void loadMovingPushPack(const std::filesystem::path &directory) {
        const auto packRoot = directory / "push-through-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "moving_push.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:moving_push"},
                "components": {"minecraft:pushable_by_entity": {}},
                "component_groups": {"resistant": {"minecraft:push_through": {"value": 0.5}}}
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});
    }

    void mobPushPairsRunInBothDirections() {
        MovingPushMob::Observations observations;
        ServerNetworkHandler owner("post-move-push-directions", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto &left = addMovingPushMob(owner, level, 82, 0.5f, observations);
        auto &right = addMovingPushMob(owner, level, 83, 0.75f, observations);
        right.setPosition(Vector3f(0.75f, 64.0f, 0.625f));
        left.setMotion(Vector3f(0.0f, 0.25f, 0.0f));
        right.addComponentGroup("resistant");
        const int64_t first = owner.getActors().begin()->first;
        const int64_t second = 82 + 83 - first;

        owner.tickActors();
        const auto &contacts = observations.mContacts;
        require(contacts.size() == 4 && contacts[0].mReceiver == second && contacts[0].mPusher == first
                        && contacts[1].mReceiver == first && contacts[1].mPusher == second
                        && contacts[2].mReceiver == first && contacts[3].mReceiver == second,
                "each initiator must push the candidate before its own reciprocal callback");
        const float expectedFirst = second == 83 ? 0.0125f : -0.025f;
        require(contacts[0].mPusherMotion.x == 0.0f
                        && std::fabs(contacts[0].mMotion.x - expectedFirst) < 0.000001f
                        && std::fabs(contacts[1].mMotion.x + expectedFirst) < 0.000001f
                        && contacts[1].mPusherMotion == contacts[0].mMotion,
                "the pair did not write each motion at its callback with the candidate's push-through");
        require(std::fabs(left.getMotion().x + 0.0375f) < 0.000001f
                        && std::fabs(right.getMotion().x - 0.0375f) < 0.000001f
                        && std::fabs(left.getMotion().z + 0.01875f) < 0.000001f
                        && std::fabs(right.getMotion().z - 0.01875f) < 0.000001f
                        && left.getMotion().y == 0.25f
                        && right.getMotion().y == 0.0f,
                "the reverse pair did not add its own candidate-scaled horizontal impulse");
    }

    void mobPushRejectsTouchingBoxesAndRiders() {
        MovingPushMob::Observations observations;
        ServerNetworkHandler owner("post-move-push-exclusions", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto &left = addMovingPushMob(owner, level, 84, 0.5f, observations);
        auto &right = addMovingPushMob(owner, level, 85, 1.0f, observations);

        owner.tickActors();
        require(observations.mContacts.empty(), "touching faces were counted as overlapping");

        right.setPosition(Vector3f(0.75f, 64.0f, 0.5f));
        right._setVehicleId(left.getUniqueId());
        left._addPassenger(right.getUniqueId());
        owner.tickActors();
        require(observations.mContacts.empty(), "a riding mob participated in the ordinary push pair");
    }

    void mountedMobSkipsDeferredPush() {
        MovingPushMob::Observations observations;
        ServerNetworkHandler owner("post-move-push-mounted", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto &mob = addMovingPushMob(owner, level, 86, 0.5f, observations);

        auto actor = std::make_unique<GravityActor>();
        actor->getAttributes() = ActorAttributes::createActorDefaults();
        actor->setPosition(Vector3f(0.75f, 64.0f, 0.5f));
        actor->moveToLevel(level);
        const int64_t actorId = actor->getUniqueId();
        owner.getActors().emplace(actorId, std::move(actor));
        mob._setVehicleId(actorId);

        owner.tickActors();
        require(observations.mFinished == 1 && observations.mContacts.empty() && mob.getMotion().x == 0.0f,
                "a passenger got a deferred contact impulse from a non-mob actor");

        mob._setVehicleId(0);
        owner.tickActors();
        require(observations.mContacts.size() == 1 && observations.mContacts.front().mPusher == actorId
                        && mob.getMotion().x < 0.0f,
                "a free-standing mob missed the existing non-mob contact");
    }

    void standaloneMobPushStaysBeforeMove() {
        MovingPushMob::Observations observations;
        ServerNetworkHandler owner("standalone-mob-push", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        addMovingPushMob(owner, level, 76, 1.15f, observations).mReceivesPushes = false;
        const Vector3f start(1.0f, 64.0f, 0.5f);
        const Vector3f noMotion(0.0f, 0.0f, 0.0f);
        for (const bool attached: {false, true}) {
            observations = {};
            MovingPushMob standalone(77, observations);
            standalone.setPosition(start);
            if (attached)
                standalone.moveToLevel(level);
            standalone.setMotion(noMotion);
            standalone.tick(owner);
            require(observations.mContacts.size() == 1 && observations.mFinishedBeforeFirstContact == 0
                            && observations.mPositionDuringPush == start && observations.mMotionDuringPush == noMotion
                            && standalone.getPosition() != start,
                    "a standalone mob skipped its pre-move push");
        }
    }

    void collisionCommitsClippedState() {
        Level level("collision-registry", 1);
        GravityActor actor;
        actor.moveToLevel(level);
        actor.setCollisionScale(0.5f);
        actor.setHighestPosition(67.0f);

        const AxisAlignedBB box(-0.15f, 64.0f, -0.15f, 0.15f, 65.0f, 0.15f);
        ActorMoveResult result;
        result.mCollidedX = true;
        result.mCollidedY = true;
        result.mOnGround = true;
        float fallDistance = 0.0f;
        PostMoveTravelVelocitySystem::apply(actor, actor.getPhysics(), box, Vector3f(1.0f, -2.0f, 3.0f), result,
                                            LiquidContact{}, fallDistance);
        const auto &state = actor.getLevelEntity().get<StateVectorComponent>();
        require(state.mPosition.x == 0.0f && std::fabs(state.mPosition.y - 64.0f) < 0.00001f
                        && state.mPosition.z == 0.0f && state.mPositionDelta == Vector3f(0.0f, 0.0f, 3.0f),
                "post-move must put the feet at the bottom of the scaled box and clip the collided motion axes");
        require(actor.isOnGround() && std::fabs(fallDistance - 3.0f) < 0.00001f && actor.getFallDistance() == 0.0f,
                "landing must observe the committed position before resetting fall distance");
    }

    class RestitutionActor final : public ServerActor {
    public:
        RestitutionActor() : ServerActor(84, "test:restitution") {}

        PhysicsComponent getPhysics() const override {
            PhysicsComponent physics;
            physics.mPushable = false;
            physics.mStepHeight = 0.0f;
            physics.mGravityAfterMove = true;
            physics.mDefinitionFriction = true;
            physics.mBounciness = 0.5f;
            physics.mFrictionModifier = 0.0f;
            physics.mAirDragModifier = 0.0f;
            physics.mUniformAirDrag = true;
            return physics;
        }

        void causeFallDamage(ServerNetworkHandler &, float distance) override {
            mLandingDistance = distance;
            mLandingMotion = getMotion();
        }

        float mLandingDistance = 0.0f;
        Vector3f mLandingMotion;
    };

    void restitutionUsesCommittedPositionAndRequestedMotion() {
        ServerNetworkHandler owner("restitution-order", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const BlockState stone("minecraft:stone");
        level.setBlockState(0, 63, 0, stone);
        level.setBlockState(1, 63, 0, BlockState("minecraft:slime"));
        level.setBlockState(2, 64, 0, stone);
        level.setBlockState(2, 65, 0, stone);

        for (const bool sneaks: {false, true}) {
            RestitutionActor actor;
            actor.moveToLevel(level);
            actor.setPosition(Vector3f(0.5f, 64.25f, 0.5f));
            actor.setHighestPosition(67.0f);
            actor.setMotion(Vector3f(1.5f, -0.5f, 0.125f));
            actor.getFlags().set(ActorFlag::Sneaking, sneaks);
            ActorMovementSystem::tick(owner, actor);

            const Vector3f position = actor.getPosition();
            require(std::fabs(position.x - 1.7f) < 0.00001f && position.y == 64.0f && position.z == 0.625f
                            && actor.isOnGround() && actor.hasHorizontalCollision(),
                    "the corner collision did not commit the clipped feet position");
            // the committed feet are over slime, while the move started above stone; sneaking, only the actor's own
            // bounciness is left of the bounce
            const float bounce = sneaks ? 0.25f : 0.5f;
            const float corrected =
                    RestitutionSystem::correctedGravity(PhysicsComponent::DEFAULT_GRAVITY, -0.5f, -0.25f);
            const Vector3f motion = actor.getMotion();
            require(motion.x == -0.75f && std::fabs(motion.y - (bounce + corrected)) < 0.00001f && motion.z == 0.125f,
                    "wall and floor restitution must use the requested motion and the final block below");
            require(actor.mLandingDistance == 3.0f && actor.getFallDistance() == 0.0f
                            && actor.mLandingMotion == motion,
                    "landing did not retain the fall distance and observe the final motion");
        }
    }

    void physicsKindsFollowConstructorsAndTransfer() {
        Level first("physics-kinds-first", 1);
        Level second("physics-kinds-second", 1, 0, DimensionType::Nether);
        const ActorSize size{0.25f, 0.25f};
        ExperienceOrbActor orb(50, "minecraft:xp_orb");
        FireworksRocketActor firework(51, "minecraft:fireworks_rocket", size);
        ThrownTridentActor trident(52, "minecraft:thrown_trident", size);
        ThrownProjectileActor thrown(53, "test:thrown", size);
        SizedActor dataProjectile(54, "test:data_projectile", size, true);
        require(orb.hasKind<ExperienceOrbFlagComponent>() && firework.hasKind<FireworksRocketFlagComponent>()
                        && firework.hasKind<ProjectileFlagComponent>() && trident.hasKind<ProjectileFlagComponent>()
                        && trident.hasKind<ThrownTridentFlagComponent>() && thrown.hasKind<ProjectileFlagComponent>()
                        && !thrown.hasKind<ThrownTridentFlagComponent>() && !orb.hasKind<ProjectileFlagComponent>(),
                "detached actor constructors did not set their physics kinds");

        for (Actor *actor: std::initializer_list<Actor *>{&orb, &firework, &trident, &thrown, &dataProjectile})
            actor->moveToLevel(first);
        require(orb.getLevelEntity().all_of<ExperienceOrbFlagComponent>()
                        && firework.getLevelEntity().all_of<ProjectileFlagComponent, FireworksRocketFlagComponent>()
                        && trident.getLevelEntity().all_of<ProjectileFlagComponent, ThrownTridentFlagComponent>()
                        && thrown.getLevelEntity().all_of<ProjectileFlagComponent>(),
                "attachment lost an exact or inherited physics kind");
        // as in the game, a definition projectile carries the projectile tag too: the tag is no class to cast to
        require(dataProjectile.isProjectile() && dataProjectile.getLevelEntity().all_of<ProjectileFlagComponent>()
                        && dynamic_cast<ProjectileActor *>(static_cast<Actor *>(&dataProjectile)) == nullptr,
                "a definition projectile lost its projectile tag or became a projectile class");

        const auto old = trident.getLevelEntity();
        trident.moveToLevel(second);
        require(!first.getActorRegistry().any_of<ProjectileFlagComponent, ThrownTridentFlagComponent>(old.entity())
                        && trident.getLevelEntity().all_of<ProjectileFlagComponent, ThrownTridentFlagComponent>(),
                "native projectile kinds did not transfer with the actor");
    }

    void attachedAndDetachedFireworksUseTheSamePhysics() {
        ServerNetworkHandler owner("firework-kinds", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const Vector3f start(0.0f, 64.0f, 0.0f);
        const Vector3f motion(0.25f, 0.125f, -0.5f);
        const auto addRocket = [&](int64_t id) -> ServerActor & {
            auto rocket = std::make_unique<FireworksRocketActor>(id, "minecraft:fireworks_rocket", ActorSize{0.25f, 0.25f});
            rocket->getAttributes() = ActorAttributes::createActorDefaults();
            rocket->setPosition(start);
            rocket->setMotion(motion);
            rocket->getProjectileData().mFireworkLifetime = 100;
            return *owner.getActors().emplace(id, std::move(rocket)).first->second;
        };
        ServerActor &attached = addRocket(55);
        attached.moveToLevel(level);
        ServerActor &detached = addRocket(56);

        owner.tickActors();
        require(attached.getProjectileData().mFireworkAge == 1 && detached.getProjectileData().mFireworkAge == 1,
                "a rocket skipped the firework movement branch");
        require(attached.getMotion() == detached.getMotion() && attached.getPosition() == detached.getPosition(),
                "registry and detached rockets diverged");
    }

    class SnapshotActor final : public ServerActor {
    public:
        SnapshotActor(int64_t id, std::vector<int64_t> &ticks) : ServerActor(id, "test:snapshot"), mTicks(ticks) {}

        bool isDrawnByPlugin() const override {
            return true;
        }

        void tick(ServerNetworkHandler &owner) override {
            mTicks.push_back(getUniqueId());
            if (mRemove == 0)
                return;

            owner.removeActor(mRemove);
            const int64_t spawned = 59;
            auto next = std::make_unique<SnapshotActor>(spawned, mTicks);
            next->moveToLevel(owner.getLevelFor(*this));
            owner.getActors().emplace(spawned, std::move(next));
            mRemove = 0;
        }

        int64_t mRemove = 0;

    private:
        std::vector<int64_t> &mTicks;
    };

    void physicsTickKeepsItsIdSnapshot() {
        std::vector<int64_t> ticks;
        ServerNetworkHandler owner("physics-snapshot", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto &actors = owner.getActors();
        for (const int64_t id: {57, 58}) {
            auto actor = std::make_unique<SnapshotActor>(id, ticks);
            actor->getAttributes() = ActorAttributes::createActorDefaults();
            actor->moveToLevel(level);
            actors.emplace(id, std::move(actor));
        }
        const int64_t first = actors.begin()->first;
        static_cast<SnapshotActor &>(*actors.begin()->second).mRemove = 57 + 58 - first;

        owner.tickActors();
        require(ticks == std::vector<int64_t>{first} && actors.contains(59),
                "the physics snapshot included a removed or newly added actor");
        ticks.clear();
        owner.tickActors();
        require(ticks.size() == 2 && (ticks[0] == 59 || ticks[1] == 59),
                "the next physics snapshot omitted the added actor");
    }

    void movementControlsFollowTheActor() {
        class TransferProbeSlime final : public SlimeActor {
        public:
            using SlimeActor::SlimeActor;

            bool mRejectTransfer = false;

            entt::handle entity() const {
                return _entity();
            }

        protected:
            void _copyComponentsTo(entt::handle destination) const override {
                SlimeActor::_copyComponentsTo(destination);
                if (mRejectTransfer)
                    throw std::runtime_error("probe rejected the controls transfer");
            }
        };

        Level first("control-first", 1);
        {
            TransferProbeSlime mob(63, SlimeActor::IDENTIFIER);
            auto &ride = mob.getRideControl();
            ride.mIntent = Vector3f(0.5f, 0.0f, 1.0f);
            mob.entity().emplace<DashCooldownTimerComponent>(42);
            mob.entity().emplace<BoostableComponent>(3, 8, 1.5f);
            const Vector3f target(16.0f, 64.0f, 8.0f);
            mob.getNavigation().moveTo(target, 0.25f);
            mob.getMoveControl().setWantedPosition(target, 0.25f);
            mob.getLookControl().setLookAt(target);
            mob.getJumpControl().jump();

            // the controls are values on the entity: the accessors follow it, the ride control stays in the mob
            const auto verify = [&] {
                const entt::handle entity = mob.entity();
                require(&mob.getNavigation() == &entity.get<NavigationComponent>().mNavigation
                                && &std::as_const(mob).getNavigation() == &entity.get<NavigationComponent>().mNavigation
                                && &mob.getMoveControl() == &entity.get<MoveControlComponent>().mMoveControl
                                && &mob.getLookControl() == &entity.get<LookControlComponent>().mLookControl
                                && &mob.getJumpControl() == &entity.get<JumpControlComponent>().mJumpControl
                                && entity.all_of<BodyControlComponent>() && &mob.getRideControl() == &ride,
                        "a mob control accessor did not read the entity's component");
                const auto *boost = entity.try_get<BoostableComponent>();
                require(ride.mIntent == Vector3f(0.5f, 0.0f, 1.0f)
                                && entity.get<DashCooldownTimerComponent>().mTicks == 42 && boost != nullptr
                                && boost->mTicks == 3 && boost->mDuration == 8 && boost->mSpeedMultiplier == 1.5f,
                        "membership changed a ride intent or timer");
                const MoveControl &move = mob.getMoveControl();
                require(!mob.getNavigation().isDone() && move.hasWanted() && move.getWantedPosition() == target
                                && mob.getLookControl().hasLookAt(),
                        "membership discarded a pending movement or look request");
            };

            mob.moveToLevel(first);
            const auto initial = mob.getLevelEntity();
            verify();

            {
                Level second("control-second", 1, 0, DimensionType::Nether);
                mob.mRejectTransfer = true;
                bool rejected = false;
                try {
                    mob.moveToLevel(second);
                } catch (const std::runtime_error &) {
                    rejected = true;
                }
                require(rejected && mob.getLevelEntity() == initial, "a failed controls transfer lost source membership");
                verify();

                mob.mRejectTransfer = false;
                mob.moveToLevel(second);
                require(!initial && mob.getLevelEntity().all_of<NavigationComponent, MoveControlComponent,
                                                                LookControlComponent, JumpControlComponent>(),
                        "the transfer lost the movement control components");
                verify();
            }
            require(!mob.getLevelEntity(), "level teardown left the mob attached");
            verify();

            mob.moveToLevel(first);
            verify();

            SlimeActor restored(64, SlimeActor::IDENTIFIER);
            restored.loadNbt(mob.saveNbt());
            require(restored.getRideControl().mIntent == Vector3f(), "transient ride controls persisted in NBT");

            RideControlSystem::reset(mob);
            require(&mob.getRideControl() == &ride && ride.mIntent == Vector3f()
                            && mob.entity().all_of<DashCooldownTimerComponent, BoostableComponent>(),
                    "reset changed the control reference or failed to preserve the dash cooldown and boost");
        }
    }

    enum class MobPhase { Movement, Push, Goals };

    class OrderedGoal final : public Goal {
    public:
        using Action = std::function<void(ServerNetworkHandler &, MobActor &)>;

        OrderedGoal(std::vector<MobPhase> &phases, int64_t peer, const Action &action)
                : mPhases(phases), mPeer(peer), mAction(action) {}

        bool canUse(ServerNetworkHandler &, MobActor &) override {
            return true;
        }

        void tick(ServerNetworkHandler &owner, MobActor &mob) override {
            mPhases.push_back(MobPhase::Goals);
            if (auto *peer = static_cast<MobActor *>(owner.getActor(mPeer)))
                require(peer->getRotation().y == 0.0f, "another mob ran a control before all goals finished");
            const auto position = mob.getPosition();
            // east and one step up: the move control turns the mob, then asks how high it can step
            mob.getMoveControl().setWantedPosition(Vector3f(position.x + 0.9f, position.y + 1.0f, position.z), 1.0f);
            mob.getJumpControl().jump();
            if (mAction)
                mAction(owner, mob);
        }

    private:
        std::vector<MobPhase> &mPhases;
        int64_t mPeer;
        const Action &mAction;
    };

    class AiOrderMob final : public CowActor {
    public:
        AiOrderMob(int64_t id, std::vector<MobPhase> &phases, int64_t peer)
                : CowActor(id, "test:ai_order"), mPhases(phases), mPeer(peer) {
            getAttributes() = ActorAttributes::createActorDefaults();
        }

        PhysicsComponent getPhysics() const override {
            if (mOnPhysicsCheck)
                mOnPhysicsCheck();
            PhysicsComponent physics;
            physics.mHasGravity = false;
            physics.mHasCollision = false;
            return physics;
        }

        std::optional<EntityDefinitions::MovementControl> getBuiltInMovement() const override {
            return EntityDefinitions::MovementControl();
        }

        void tickMovement(ServerNetworkHandler &owner) override {
            ServerActor::tickMovement(owner);
            mPhases.push_back(MobPhase::Movement);
        }

        void onPushedBy(ServerNetworkHandler &, int64_t) override {
            mPhases.push_back(MobPhase::Push);
            if (mDestination != nullptr)
                moveToLevel(*mDestination);
        }

        Level *mDestination = nullptr;
        OrderedGoal::Action mOnGoal;
        std::function<void()> mOnPhysicsCheck;

    protected:
        void registerGoals(GoalSelector &selector) override {
            selector.addGoal(0, std::make_unique<OrderedGoal>(mPhases, mPeer, mOnGoal));
        }

    private:
        std::vector<MobPhase> &mPhases;
        int64_t mPeer;
    };

    void managedMobAiRunsAfterMovementAndPush() {
        for (const bool transfer: {false, true}) {
            std::vector<MobPhase> phases;
            ServerNetworkHandler owner("mob-ai-order", "", 1);
            World &world = owner.getWorlds().getDefault();
            Level &level = world.getOverworld();
            const auto add = [&](int64_t id, int64_t peer, float x) -> AiOrderMob & {
                auto mob = std::make_unique<AiOrderMob>(id, phases, peer);
                mob->setPosition(Vector3f(x, 100.0f, 0.5f));
                mob->moveToLevel(level);
                return static_cast<AiOrderMob &>(*owner.getActors().emplace(id, std::move(mob)).first->second);
            };
            AiOrderMob &first = add(81, 82, 2.0f);
            AiOrderMob &second = add(82, 81, 2.3f);
            if (transfer)
                first.mDestination = &world.getLevel(DimensionType::Nether);

            owner.tickActors();
            if (transfer) {
                require(first.getDimension() == DimensionType::Nether && first.getRotation().y == 0.0f,
                        "a mob transferred in the push phase still ran an AI control");
                require(std::count(phases.begin(), phases.end(), MobPhase::Goals) == 1,
                        "the AI queue ran a goal for an invalidated level membership");
                continue;
            }

            require(phases == std::vector{MobPhase::Movement, MobPhase::Movement, MobPhase::Push, MobPhase::Push,
                                          MobPhase::Goals, MobPhase::Goals},
                    "managed mob goals ran before the finalized movement and push phase");
            require(first.getPosition().x == 2.0f && second.getPosition().x == 2.3f
                            && first.isJumping() && second.isJumping(),
                    "controls changed the previous phase's displacement or skipped the jump request");
            // east is -90 degrees, 30 at most on each tick
            require(first.getRotation().y == -30.0f && second.getRotation().y == -30.0f,
                    "the move control did not turn the mobs towards their destination");
        }
    }

    // in its world the mob keeps its entity; to another world its components move to a new one
    void managedMoveControlSurvivesItsOwnTransfer(bool otherWorld) {
        std::vector<MobPhase> phases;
        ServerNetworkHandler owner("control-transfer", "", 1);
        World &world = owner.getWorlds().getDefault();
        auto actor = std::make_unique<AiOrderMob>(84, phases, 0);
        actor->setPosition(Vector3f(2.0f, 100.0f, 0.5f));
        actor->moveToLevel(world.getOverworld());
        auto &mob = static_cast<AiOrderMob &>(ActorLevelRegistryProbe::addActor(owner, std::move(actor)));
        const auto initial = mob.getLevelEntity();
        Level &destination = otherWorld ? owner.getWorlds().add("control-transfer-other", 1, 0).getOverworld()
                                        : world.getLevel(DimensionType::Nether);
        bool inControlPhase = false;
        mob.mOnGoal = [&](ServerNetworkHandler &, MobActor &) { inControlPhase = true; };
        mob.mOnPhysicsCheck = [&] {
            if (inControlPhase) {
                inControlPhase = false;
                mob.moveToLevel(destination);
            }
        };

        owner.tickActors();

        require((otherWorld ? !initial : mob.getLevelEntity() == initial) && mob.isIn(destination)
                        && mob.getLevelEntity().registry() == &destination.getActorRegistry()
                        && &mob.getMoveControl() == &mob.getLevelEntity().get<MoveControlComponent>().mMoveControl,
                "move control lost its component during a synchronous level transfer");
        require(!inControlPhase && mob.getMoveControl().hasWanted() && mob.getRotation().y == -30.0f,
                "transfer interrupted the in-progress move control");
        require(!mob.isJumping(), "a transferred mob still ran jump control in its old request");
    }

    void managedMobWithoutGoalsStillRunsTargetSyncAndControls() {
        class MobWithoutGoals final : public CowActor {
        public:
            using CowActor::CowActor;

            bool syncsTargetData() const override {
                ++mTargetChecks;
                return true;
            }

            mutable int32_t mTargetChecks = 0;
        };

        ServerNetworkHandler owner("mob-ai-without-goals", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto actor = std::make_unique<MobWithoutGoals>(83, "test:without_goals");
        actor->getAttributes() = ActorAttributes::createActorDefaults();
        actor->setPosition(Vector3f(2.0f, 100.0f, 0.5f));
        actor->moveToLevel(level);
        auto &mob = static_cast<MobWithoutGoals &>(ActorLevelRegistryProbe::addActor(owner, std::move(actor)));
        ServerActor *target = owner.spawnActor(level, "minecraft:pig", Vector3f(8.0f, 100.0f, 0.5f));
        require(target != nullptr && mob.setTarget(owner, target->getRuntimeId()), "the target fixture did not start");
        mob.getJumpControl().jump();

        owner.tickActors();

        require(!mob.getLevelEntity().all_of<GoalSelectorComponent>(), "the fixture created a goal selector");
        require(mob.mTargetChecks == 1 && mob.isJumping(),
                "a queued mob without goals skipped target sync or jump control");
    }

    void mobAiRequestsRecheckOwnershipAndRegistry() {
        enum class Mutation { Remove, Extract, Transfer, MoveLevel, DestroyLevel };
        for (const Mutation mutation: {Mutation::Remove, Mutation::Extract, Mutation::Transfer,
                                       Mutation::MoveLevel, Mutation::DestroyLevel}) {
            std::vector<MobPhase> phases;
            std::vector<int64_t> goals;
            ServerNetworkHandler owner("mob-ai-registry-lifecycle", "", 1);
            World &world = owner.getWorlds().getDefault();
            Level &normal = world.getOverworld();
            auto temporary = std::make_unique<Level>("mob-ai-temporary", 1);
            Level moved("mob-ai-moved", 1);
            for (int64_t id = 100; id < 103; ++id) {
                auto mob = std::make_unique<AiOrderMob>(id, phases, 0);
                mob->setUniqueId(id + 1000);
                mob->setPosition(Vector3f(static_cast<float>(id - 100) * 2.0f + 0.5f, 100.0f, 0.5f));
                mob->moveToLevel(normal);
                ActorLevelRegistryProbe::addActor(owner, std::move(mob));
            }
            const auto &actors = owner.getActorMap();
            std::vector<int64_t> expected;
            for (const auto &entry: actors) {
                expected.push_back(entry.first);
                static_cast<AiOrderMob &>(*entry.second).mOnGoal = [&](ServerNetworkHandler &, MobActor &mob) {
                    goals.push_back(mob.getUniqueId());
                };
            }

            const int64_t driverId = expected.front();
            const int64_t victimId = expected[1];
            auto &driver = static_cast<AiOrderMob &>(*actors.at(driverId));
            auto &victim = static_cast<AiOrderMob &>(*actors.at(victimId));
            if (mutation == Mutation::MoveLevel || mutation == Mutation::DestroyLevel)
                victim.moveToLevel(*temporary);
            const auto before = victim.getLevelEntity();
            decltype(owner.getActors().extract(victimId)) extracted;
            auto *exposedActors = mutation == Mutation::Extract ? &owner.getActors() : nullptr;
            driver.mOnGoal = [&](ServerNetworkHandler &handler, MobActor &mob) {
                goals.push_back(mob.getUniqueId());
                switch (mutation) {
                    case Mutation::Remove:
                        handler.removeActor(victimId);
                        break;
                    case Mutation::Extract:
                        extracted = exposedActors->extract(victimId);
                        break;
                    case Mutation::Transfer:
                        victim.moveToLevel(world.getLevel(DimensionType::Nether));
                        break;
                    case Mutation::MoveLevel:
                        moved = std::move(*temporary);
                        temporary.reset();
                        break;
                    case Mutation::DestroyLevel:
                        temporary.reset();
                        break;
                }
            };

            owner.tickActors();
            if (mutation != Mutation::MoveLevel)
                expected.erase(expected.begin() + 1);
            require(goals == expected, "AI requests changed the actor order or survived an invalidated membership");
            if (mutation == Mutation::MoveLevel) {
                require(victim.getLevelEntity() == before && before.registry() == &moved.getActorRegistry()
                                && victim.isJumping(),
                        "moving a level cancelled the requests of its transferred registry");
            } else if (mutation == Mutation::Remove) {
                require(owner.getActor(victimId) == nullptr, "the goal callback did not remove the actor");
            } else {
                require(!victim.isJumping(), "an invalidated AI request still ran jump control");
                if (mutation == Mutation::Extract)
                    require(!extracted.empty() && victim.getLevelEntity() == before,
                            "the ownership fixture did not retain the extracted actor's level membership");
                if (mutation == Mutation::DestroyLevel)
                    require(!victim.getLevelEntity(), "tearing down a level left an AI request attached");
            }
        }
    }

    void directMobAiKeepsItsInlineOrder() {
        std::vector<MobPhase> phases;
        ServerNetworkHandler owner("direct-mob-ai", "", 1);
        AiOrderMob mob(83, phases, 0);
        mob.setPosition(Vector3f(2.0f, 100.0f, 0.5f));
        mob.moveToLevel(owner.getWorlds().getDefault().getOverworld());
        mob.setOnGround(true);

        mob.tick(owner);
        require(phases == std::vector{MobPhase::Goals, MobPhase::Movement} && mob.getPosition().y > 100.0f
                        && mob.getRotation().y != 0.0f,
                "a direct mob tick deferred its goal, jump or body rotation");
    }

    void ownerFollowsTheActor() {
        Level overworld("owner-overworld", 1);
        SlimeActor actor(41, "minecraft:slime");
        actor.setOwnerUniqueId(501);
        actor.moveToLevel(overworld);
        const auto initial = actor.getLevelEntity();
        require(actor.getOwnerUniqueId() == 501 && initial.get<ActorOwnerComponent>().mActor == &actor,
                "entering a level lost the owner or the entity's link to its actor");
        actor.setOwnerUniqueId(702);
        require(actor.saveNbt().getLong("OwnerNew", 0) == MobActor::NO_OWNER,
                "the mob save must use the tame owner field");
        {
            Level nether("owner-nether", 1, 0, DimensionType::Nether);
            actor.moveToLevel(nether);
            require(!initial && actor.getOwnerUniqueId() == 702
                            && actor.getLevelEntity().get<ActorOwnerComponent>().mActor == &actor,
                    "the mob lost its owner or its link during transfer");
        }
        require(!actor.getLevelEntity() && actor.getOwnerUniqueId() == 702,
                "level teardown discarded the owner");

        ServerActor ordinary(42, "test:actor");
        ordinary.moveToLevel(overworld);
        ordinary.setOwnerUniqueId(702);
        const Tag saved = ordinary.saveNbt();
        require(saved.getLong("OwnerNew", -1) == 702, "the owner did not reach the ordinary actor save");

        ServerActor restored(43, "test:actor");
        restored.loadNbt(saved);
        restored.moveToLevel(overworld);
        require(restored.getOwnerUniqueId() == 702, "loading a save outside any world discarded the owner");
        require(ServerActor(44, "test:actor").getOwnerUniqueId() == -1, "a new actor has an owner");
    }

    void registryFollowsTheLevel() {
        Level destination("registry-destination", 1);
        TestActor incoming(11);
        TestActor replaced(12);
        replaced.moveToLevel(destination);
        {
            Level source("registry-source", 1, 0, DimensionType::Nether);
            incoming.moveToLevel(source);
            const entt::handle handle = incoming.getLevelEntity();
            destination = std::move(source);
            require(!replaced.getLevelEntity(), "replacing a level left an actor linked to its old contents");
            require(incoming.getLevelEntity() == handle && handle.registry() == &destination.getActorRegistry(),
                    "moving a level did not preserve its actors' registry");
        }
        require(static_cast<bool>(incoming.getLevelEntity()), "destroying the moved-from level detached its old actor");

        incoming.setDimension(DimensionType::Overworld);
        require(!incoming.getLevelEntity(), "a direct dimension change kept the previous registry entity");
        {
            Level temporary("registry-temporary", 1);
            incoming.moveToLevel(temporary);
            incoming.setPosition(Vector3f(1.0f, 71.0f, 13.0f));
        }
        require(!incoming.getLevelEntity(), "destroying a level left an actor with a stale registry");
        require(incoming.getPosition() == Vector3f(1.0f, 71.0f, 13.0f),
                "destroying the level lost or invalidated the actor's position");
    }

    class EntityProbeCow final : public CowActor {
    public:
        using CowActor::CowActor;

        entt::handle entity() const {
            return _entity();
        }
    };

    void behaviourStateFollowsTheMob() {
        Level first("behaviour-first", 1);
        Level second("behaviour-second", 1);
        EntityProbeCow cow(54, "minecraft:cow");
        cow.moveToLevel(first);
        const MobActor &reader = cow;
        require(!reader.getDweller().isActive() && !reader.getAdmiration().isAdmiring() && !reader.isCelebrating()
                        && !cow.entity()
                                    .any_of<AdmireItemComponent, AreaAttackComponent, CelebrateHuntComponent,
                                            DwellerComponent, ExplodeComponent>(),
                "reading the behaviour state of a plain mob created its components");

        cow.getDweller().queueRaidJoin();
        cow.getAdmiration().resumeAfterLoad();
        cow.getExplode();
        cow.entity().emplace<CelebrateHuntComponent>(nullptr, 40, 3);
        cow.entity().emplace<AreaAttackComponent>().mCooldowns[7] = 90;
        const entt::handle left = cow.getLevelEntity();
        cow.moveToLevel(second);
        const entt::handle placed = cow.getLevelEntity();
        require(!left && placed.all_of<ExplodeComponent>() && reader.getDweller().isRaidJoinQueued()
                        && !reader.getAdmiration().isIdle() && reader.isCelebrating()
                        && placed.get<CelebrateHuntComponent>().mSoundTicks == 3
                        && placed.get<AreaAttackComponent>().mCooldowns.at(7) == 90,
                "a world change lost some of the mob's behaviour state");
    }

    void entityExistsFromCreation() {
        TestActor actor(50);
        const entt::handle outside = actor.entity();
        require(outside && !actor.getLevelEntity() && outside.get<ActorOwnerComponent>().mActor == &actor
                        && outside.all_of<DimensionTypeComponent, FallDistanceComponent,
                                          StateVectorComponent, ActorRotationComponent, ActorHeadRotationComponent,
                                          TagsComponent<IDType<LevelTagSetIDType>>>()
                        && !outside.any_of<ActorLimitedLifetimeComponent, MobBodyRotationComponent>(),
                "an actor outside any world has no entity or the wrong components");
        const Vector3f position(1.0f, 2.0f, 3.0f);
        actor.setPosition(position);
        actor.addTag("created");

        Level level("creation-level", 1);
        actor.moveToLevel(level);
        const entt::handle placed = actor.getLevelEntity();
        require(!outside && placed && actor.entity() == placed && placed.registry() == &level.getActorRegistry(),
                "entering a world did not move the entity into the world's registry");
        require(actor.getPosition() == position && &actor.getPosition() == &placed.get<StateVectorComponent>().mPosition
                        && &actor.getTags() == &placed.get<TagsComponent<IDType<LevelTagSetIDType>>>().mTags
                        && actor.hasTag("created"),
                "entering a world lost the state set before");

        actor.setDimension(DimensionType::Nether);
        const entt::handle left = actor.entity();
        require(!placed && !actor.getLevelEntity() && left && left.registry() == outside.registry()
                        && left.get<DimensionTypeComponent>().mDimensionType == DimensionType::Nether
                        && actor.getPosition() == position && actor.hasTag("created"),
                "leaving the level did not keep the actor's entity outside any world");

        EntityProbeCow cow(51, "minecraft:cow");
        const entt::handle created = cow.entity();
        require(!cow.getLevelEntity()
                        && created.all_of<MobFlagComponent, ActorOwnerComponent, BreedableComponent, AgeableComponent,
                                          SitComponent, MountTamingComponent, BreathableComponent,
                                          MobDefinitionComponent, NavigationComponent, MoveControlComponent,
                                          LookControlComponent, JumpControlComponent, BodyControlComponent,
                                          ActorEquipmentComponent, MobBodyRotationComponent>(),
                "a new mob lacks its class components");
        cow.setAirSupply(7);
        cow.getEquipment().ensureInventorySize(3);
        require(created.get<BreathableComponent>().mAirSupply == 7
                        && created.get<ActorEquipmentComponent>().mEquipment.getInventorySize() == 3,
                "a mob outside any world wrote no component");
        const Vector3f facing(5.0f, 90.0f, 120.0f);
        cow.setRotation(facing);
        require(created.get<MobBodyRotationComponent>().mBodyRot == facing.y && cow.getBodyRotation() == facing.y,
                "a mob's body did not turn with its yaw");
        cow.moveToLevel(level);
        const entt::handle mob = cow.getLevelEntity();
        require(!created && cow.getAirSupply() == 7 && cow.getEquipment().getInventorySize() == 3
                        && &cow.getEquipment() == &mob.get<ActorEquipmentComponent>().mEquipment
                        && mob.get<BreathableComponent>().mAirSupply == 7,
                "entering a world lost the mob's components");
        require(cow.getRotation() == facing
                        && cow.getLevelEntity().get<MobBodyRotationComponent>().mBodyRot == facing.y,
                "entering a world lost the mob's rotation or its body yaw");

        ServerPlayer player(NetworkIdentifier("creation-player", 52), 52);
        player.moveToLevel(level);
        const int fullAir = ServerPlayer::MAX_AIR_SUPPLY;
        require(player.getAirSupply() == fullAir
                        && player.getLevelEntity().get<BreathableComponent>().mAirSupply == fullAir,
                "a new player does not start with full air in its component");
        player.setAirSupply(-3);
        Level other("creation-other-level", 1);
        player.moveToLevel(other);
        require(player.getAirSupply() == -3 && player.getLevelEntity().get<BreathableComponent>().mAirSupply == -3,
                "a world change lost the player's air supply");

        player.setGameType((int32_t) GameType::Creative);
        player.setFlying(true);
        player.setXuid("2535400000000001");
        player.startCooldown("shield", 10, 100);
        player.setSleeping(Vector3i(1, 2, 3));
        player.gainRaidOmenAt(Vector3i(4, 5, 6));
        player.gainRaidOmenAt(Vector3i(7, 8, 9));
        player.getFogStack().push_back({"minecraft:fog_hell", "tag"});
        player.getWardenSpawnTracker().increase();
        player.setInputLocked(6, true);
        player.getSwimAmount().mCurrent = 0.5f;
        player.getSneakSpeed().mInputMultiplier = 0.6f;
        player.getDolphinScan().mTicks = 7;
        player.trackGlideStart(12);
        player.moveToLevel(level);
        const entt::handle self = player.getLevelEntity();
        require(self.get<ActorGameTypeComponent>().mGameType == player.getGameType() && player.isCreative()
                        && self.get<AbilitiesComponent>().mFlying && player.isFlying()
                        && self.get<UserEntityIdentifierComponent>().mXuid == player.getXuid()
                        && player.getCooldownRemaining("minecraft:shield", 60) == 50 && player.isSleeping()
                        && player.getFogStack().size() == 1 && player.getWardenSpawnTracker().mLevel == 1,
                "a world change lost some of the player's state");
        require(player.isInputLocked(6) && player.getSwimAmount().mCurrent == 0.5f
                        && player.getSneakSpeed().mInputMultiplier == 0.6f && player.getDolphinScan().mTicks == 7
                        && player.trackGlideStart(99) == 12,
                "a world change lost some of the player's movement");
        player.endGlide();
        require(player.trackGlideStart(99) == 99, "a new glide kept the start of the last one");
        player.clearSleeping();
        require(!self.all_of<PlayerIsSleepingFlagComponent>() && !player.isWatchingEndCredits(),
                "a woken player kept its sleeping flag");
        require(player.takeRaidOmenPosition() == Vector3i(4, 5, 6) && !player.takeRaidOmenPosition().has_value(),
                "the raid omen lost its first position or gave it twice");
        player.setGameType((int32_t) GameType::Spectator);
        player.setFlying(false);
        require(player.isFlying() && !player.canToggleFlight(), "a spectator could land");

        ServerActor shot(53, "test:shot");
        shot.setProjectile(true);
        shot.getProjectileData().mPunchLevel = 2;
        shot.moveToLevel(level);
        const entt::handle shotEntity = shot.getLevelEntity();
        require(shot.isProjectile() && shotEntity.all_of<ProjectileFlagComponent>()
                        && shot.getProjectileData().mPunchLevel == 2
                        && &shot.getProjectileData() == &shotEntity.get<ProjectileComponent>().mData,
                "entering a world lost the projectile flag or its flight");

        cow.getLevelEntity().emplace<TimerComponent>(TimerComponent{nullptr, 1234, true, true});
        cow.moveToLevel(other);
        const auto *timer = cow.getLevelEntity().try_get<TimerComponent>();
        require(timer != nullptr && timer->mStamp == 1234 && timer->mExecuted && timer->mLoaded,
                "a world change lost the mob's loaded timer");

        cow.getLevelEntity().emplace<TeleportComponent>(TeleportComponent{5});
        cow.moveToLevel(level);
        const auto *teleport = cow.getLevelEntity().try_get<TeleportComponent>();
        require(teleport != nullptr && teleport->mCountdown == 5, "a world change lost the mob's teleport countdown");
    }

    void worldDimensionsShareOneRegistry() {
        TestActor actor(40);
        TestActor neighbour(41);
        {
            World world(9, "registry-world", 1, 0);
            Level &overworld = world.getOverworld();
            Level &nether = world.getLevel(DimensionType::Nether);
            require(&overworld.getActorRegistry() == &nether.getActorRegistry()
                            && &overworld.getActorRegistry() == &world.getLevel(DimensionType::TheEnd).getActorRegistry(),
                    "a world's dimensions do not share one registry");

            neighbour.moveToLevel(overworld);
            actor.setUniqueId(42);
            actor.moveToLevel(overworld);
            const entt::handle entity = actor.getLevelEntity();
            require(entity && entity.get<DimensionTypeComponent>().mDimensionType == DimensionType::Overworld
                            && actor.getWorldId() == 9,
                    "an actor entering a world level has no dimension component");
            const Vector3f position(4.0f, 70.0f, -2.0f);
            actor.setPosition(position);
            const Vector3f *const positionReference = &actor.getPosition();
            const Vector3f stuck(0.25f, 0.5f, 0.25f);
            actor.makeStuckInBlock(stuck);
            entity.emplace<PostMoveMobAiRequestComponent>(uint64_t{3});
            entity.emplace<PushActorsRequestComponent>(int64_t{5}, position);
            entity.emplace<ActorMovementTickNeededComponent>();
            entity.emplace<VehicleInputIntentComponent>(int64_t{42});

            actor.moveToLevel(nether);
            require(actor.getLevelEntity() == entity, "a dimension change inside a world replaced the entity");
            require(entity.get<DimensionTypeComponent>().mDimensionType == DimensionType::Nether
                            && actor.getDimension() == DimensionType::Nether && actor.isIn(nether)
                            && !actor.isIn(overworld) && !actor.sharesLevelWith(neighbour),
                    "the dimension component did not follow the level");
            require(!entity.any_of<PostMoveMobAiRequestComponent, PushActorsRequestComponent,
                                   ActorMovementTickNeededComponent, VehicleInputIntentComponent>(),
                    "requests queued in the old dimension survived the change");
            Vector3f taken;
            require(&actor.getPosition() == positionReference && actor.getPosition() == position
                            && actor.getUniqueId() == 42 && actor.takeStuckMultiplier(taken) && taken == stuck,
                    "a dimension change inside a world lost the actor's state");

            actor.moveToLevel(overworld);
            require(actor.getLevelEntity() == entity && actor.sharesLevelWith(neighbour),
                    "returning to the overworld left the actor apart from its neighbour");
            actor.moveToLevel(world.getLevel(DimensionType::TheEnd));
        }
        require(!actor.getLevelEntity() && !neighbour.getLevelEntity(), "closing a world left its actors an entity");
        require(actor.getDimension() == DimensionType::TheEnd && actor.getPosition() == Vector3f(4.0f, 70.0f, -2.0f)
                        && actor.getEventBus() == nullptr && neighbour.getDimension() == DimensionType::Overworld,
                "closing a world lost its actors' state");
    }

    void identityFollowsTheActor() {
        Level first("identity-first", 1);
        Level second("identity-second", 1, 0, DimensionType::Nether);
        EntityProbeCow cow(61, "minecraft:cow");
        const entt::handle created = cow.entity();
        require(created.get<RuntimeIDComponent>().mRuntimeId == 61
                        && created.get<ActorUniqueIDComponent>().mActorUniqueId == 61 && !cow.hasAssignedUniqueId()
                        && created.get<ActorDefinitionIdentifierComponent>().mIdentifier == "minecraft:cow"
                        && created.get<ActorDefinitionIdentifierComponent>().mInitEvent.empty(),
                "a new actor's identity components were not set at its construction");
        cow.setUniqueId(-77);
        cow.setSpawnEvent("minecraft:entity_born");
        require(cow.hasAssignedUniqueId() && created.get<ActorUniqueIDComponent>().mActorUniqueId == -77
                        && created.get<ActorDefinitionIdentifierComponent>().mInitEvent == "minecraft:entity_born",
                "the identity accessors did not write the components");

        cow.moveToLevel(first);
        cow.moveToLevel(second);
        const entt::handle placed = cow.getLevelEntity();
        require(cow.getRuntimeId() == 61 && cow.getUniqueId() == -77 && std::string(cow.getIdentifier()) == "minecraft:cow"
                        && cow.getTypeId() == "minecraft:cow" && cow.getSpawnEvent() == "minecraft:entity_born"
                        && placed.get<RuntimeIDComponent>().mRuntimeId == 61
                        && placed.get<ActorUniqueIDComponent>().mActorUniqueId == -77
                        && placed.get<ActorDefinitionIdentifierComponent>().mIdentifier == "minecraft:cow",
                "a world change lost the actor's identity");

        TestActor plain(62);
        require(plain.entity().get<RuntimeIDComponent>().mRuntimeId == 62 && plain.getUniqueId() == 62
                        && !plain.entity().all_of<ActorDefinitionIdentifierComponent>(),
                "an actor without a definition identifier got one, or lost its ids");
    }
}

namespace {
    // a spawn handler can move the actor whose position the caller passed to another world: that frees the slot
    // the position lived in, and the next actor added to the world would take it
    void spawnsKeepTheirPositionWhenTheSourceLeaves() {
        ServerNetworkHandler owner("spawn-copies", "", 1);
        Level &here = owner.getWorlds().getDefault().getOverworld();
        Level &elsewhere = owner.getWorlds().add("spawn-copies-other", 1, 0).getOverworld();
        const Vector3f at(5.5f, 70.0f, -3.5f);
        auto source = std::make_unique<ServerActor>(90, "test:actor");
        source->setUniqueId(90);
        source->setPosition(at);
        source->moveToLevel(here);
        ServerActor &mover = ActorLevelRegistryProbe::addActor(owner, std::move(source));
        auto &spawns = owner.getEventBus().before().mActorSpawn;
        const auto subscription = spawns.subscribe([&](ActorSpawnBeforeEvent &) {
            if (mover.isIn(here))
                mover.moveToLevel(elsewhere);
        });
        owner.spawnExperienceOrbs(here, mover.getPosition(), 30);
        spawns.unsubscribe(subscription);

        int orbs = 0;
        for (const auto &[id, actor]: owner.getActors()) {
            if (actor->getTypeId() != "minecraft:xp_orb")
                continue;
            ++orbs;
            require(actor->getPosition() == at, "an orb spawned away from the position its caller passed");
        }
        require(mover.isIn(elsewhere) && orbs > 1, "the spawn handler did not move the source between the orbs");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-actor-registry-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        membershipFollowsTheActor();
        metadataFollowsTheActor();
        portalStateFollowsTheActor();
        tagsKeepTheirOrderAcrossTransferAndSave();
        attributesAndEffectsFollowTheActor();
        combatStateFollowsTheActor();
        rideStateFollowsTheActor();
        kindTagFollowsTheActor<PlayerComponent>();
        kindTagFollowsTheActor<ItemActorFlagComponent>();
        kindTagFollowsTheActor<MobFlagComponent>();
        kindTagFollowsTheActor<PaintingFlagComponent>();
        failedTransferKeepsSource();
        serverActorLifetimeFollowsTheActor();
        dimensionsFollowTheActor();
        paintingDimensionsFollowTheMotive();
        pushUsesLiveLevelState();
        velocityStaysInMovementOrder();
        pushTransferCommitsToDestination();
        defaultPushUsesAnInclusiveHorizontalThreshold();
        loadMovingPushPack(directory);
        mobPushUsesFinalPositionsAndVelocities();
        mobPushSeesTheClippedBox();
        mobPushRechecksMembershipAfterCallbacks();
        mobPushSkipsReciprocalWhenTheReceiverLeaves();
        mobPushPairsRunInBothDirections();
        mobPushRejectsTouchingBoxesAndRiders();
        mountedMobSkipsDeferredPush();
        standaloneMobPushStaysBeforeMove();
        EntityDefinitions::loadPacks({});
        collisionCommitsClippedState();
        restitutionUsesCommittedPositionAndRequestedMotion();
        physicsKindsFollowConstructorsAndTransfer();
        attachedAndDetachedFireworksUseTheSamePhysics();
        physicsTickKeepsItsIdSnapshot();
        movementControlsFollowTheActor();
        managedMobAiRunsAfterMovementAndPush();
        managedMoveControlSurvivesItsOwnTransfer(false);
        managedMoveControlSurvivesItsOwnTransfer(true);
        managedMobWithoutGoalsStillRunsTargetSyncAndControls();
        mobAiRequestsRecheckOwnershipAndRegistry();
        directMobAiKeepsItsInlineOrder();
        ownerFollowsTheActor();
        registryFollowsTheLevel();
        worldDimensionsShareOneRegistry();
        behaviourStateFollowsTheMob();
        entityExistsFromCreation();
        identityFollowsTheActor();
        spawnsKeepTheirPositionWhenTheSourceLeaves();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
