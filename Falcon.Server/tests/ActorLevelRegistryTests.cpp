#include "World/Actor/Actor.h"
#include "World/Actor/Component/ActorComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Misc/PaintingActor.h"
#include "World/Actor/Mob/Hostile/SlimeActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/SizedActor.h"
#include "World/Level/Level.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
    class TestActor final : public Actor {
    public:
        using Actor::Actor;

        explicit TestActor(ActorTypeFlag kind) : Actor(13) {
            addTypeFlag(kind);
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
            const Vector3f *const positionReference = &actor.getPosition();
            const Vector3f *const motionReference = &actor.getMotion();
            require(!actor.getLevelEntity(), "a detached actor has a registry entity");

            actor.moveToLevel(overworld);
            const entt::handle first = actor.getLevelEntity();
            require(first && first.registry() == &overworld.getActorRegistry()
                            && first.get<ActorComponent>().mActor == &actor,
                    "the actor did not join the overworld registry");
            actor.moveToLevel(overworld);
            require(actor.getLevelEntity() == first, "reentering the same level replaced the entity");
            auto &state = *first.get<ActorComponents::StateVectorComponent>().mState;
            require(state.mPosition == position && &state.mPosition == positionReference
                            && &state.mMotion == motionReference,
                    "the facade did not resolve its position through the registry");
            state.mMotion = motion;
            require(actor.getMotion() == motion, "the facade did not resolve its motion through the registry");
            actor.setOnGround(true);
            actor.setHighestPosition(68.0f);
            actor.updateFallDistance();
            const Vector3f stuckMultiplier(0.25f, 0.5f, 0.75f);
            actor.makeStuckInBlock(stuckMultiplier);
            first.get<ActorCollisionStateComponent>().mHorizontalCollision = true;
            require(actor.hasHorizontalCollision() && first.get<ActorCollisionStateComponent>().mFallDistance == 4.0f,
                    "the facade did not use the registry's collision state");

            neighbour.reset();
            require(&state.mPosition == &actor.getPosition() && actor.getPosition() == position,
                    "removing another actor relocated this actor's position");

            actor.moveToLevel(nether);
            const entt::const_handle transferred = std::as_const(actor).getLevelEntity();
            require(!first && transferred && transferred.registry() == &nether.getActorRegistry()
                            && transferred.get<ActorComponent>().mActor == &actor,
                    "the actor was not transferred between registries");
            require(actor.getRuntimeId() == 10 && actor.getUniqueId() == 20
                            && actor.getWorldId() == 2 && actor.getDimension() == DimensionType::Nether,
                    "the transfer changed an external id or selected the wrong dimension");
            require(actor.getPosition() == position && actor.getMotion() == motion
                            && &actor.getPosition() == positionReference && &actor.getMotion() == motionReference,
                    "a level transfer changed the position or motion references");
            require(actor.isOnGround() && actor.hasHorizontalCollision() && actor.getFallDistance() == 4.0f,
                    "the transfer lost the collision state");
            actor.setDimension(DimensionType::Overworld);
            Vector3f taken;
            require(&actor.getPosition() == positionReference && &actor.getMotion() == motionReference,
                    "detachment changed the position or motion references");
            require(!transferred && actor.takeStuckMultiplier(taken) && taken == stuckMultiplier
                            && !actor.takeStuckMultiplier(taken),
                    "the detached actor did not retain and consume its pending stuck multiplier");
            actor.moveToLevel(nether);
            require(actor.isOnGround() && actor.getFallDistance() == 4.0f && !actor.takeStuckMultiplier(taken),
                    "reattachment did not carry the remaining collision state");
            netherEntity = actor.getLevelEntity().entity();
        }
        require(!nether.getActorRegistry().valid(netherEntity), "the actor's entity survived destruction");
    }

    template <typename Kind>
    void kindTagFollowsTheActor(ActorTypeFlag kind) {
        Level first("registry-first", 1);
        Level second("registry-second", 1);
        TestActor untagged(14);
        untagged.moveToLevel(first);
        entt::entity secondEntity = entt::null;
        {
            TestActor tagged(kind);
            require(tagged.hasTypeFlag(kind) && !tagged.getLevelEntity(), "a detached actor lost its kind");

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
            require(!tagged.getLevelEntity() && tagged.hasTypeFlag(kind), "detaching lost the actor's kind");
            require(!second.getActorRegistry().all_of<Kind>(transferred.entity()), "the tag survived detachment");

            tagged.moveToLevel(second);
            const entt::handle reattached = tagged.getLevelEntity();
            require(reattached.all_of<Kind>(), "reattachment did not restore the kind tag");
            secondEntity = reattached.entity();
        }
        require(!second.getActorRegistry().all_of<Kind>(secondEntity), "the tag survived actor destruction");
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
        const auto source = actor.getLevelEntity();

        RejectDimensions probe;
        const entt::scoped_connection listener{
            second.getActorRegistry().on_construct<AABBDimensionsComponent>().connect<&RejectDimensions::reject>(probe)};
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
        require(original.get<AABBDimensionsComponent>().mSize.mWidth == small.mWidth,
                "attachment did not seed the dimensions");
        slime.setSizeVariant(SlimeActor::LARGE_SIZE);
        require(original.get<AABBDimensionsComponent>().mSize.mHeight == large.mHeight,
                "changing a slime variant did not update the component");
        slime.setPosition(Vector3f(0.0f, 0.0f, 0.0f));
        slime.setCollisionScale(0.5f);
        const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(slime);
        require(box.mMaxX - box.mMinX == large.mWidth * 0.5f && slime.getSize().mWidth == large.mWidth,
                "collision scale changed the nominal dimensions");

        slime.moveToLevel(second);
        require(!first.getActorRegistry().all_of<AABBDimensionsComponent>(original.entity())
                        && slime.getLevelEntity().get<AABBDimensionsComponent>().mSize.mWidth == large.mWidth,
                "the dimensions did not transfer to the destination");
        slime.setDimension(DimensionType::Overworld);
        require(!slime.getLevelEntity() && slime.getSize().mWidth == large.mWidth,
                "detachment lost the nominal dimensions");

        SizedActor projectile(16, "test:sized", {0.25f, 0.5f}, true);
        projectile.moveToLevel(first);
        projectile.getLevelEntity().get<AABBDimensionsComponent>().mSize = {0.5f, 0.75f};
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
        const ActorSize size = painting.getLevelEntity().get<AABBDimensionsComponent>().mSize;
        require(size.mWidth == 4.0f && size.mHeight == 2.0f, "loading a motive did not update its nominal size");
        const AxisAlignedBB box = painting.getPaintingBounds();
        require(box.mMaxX - box.mMinX == 0.0625f && box.mMaxZ - box.mMinZ == 3.9375f,
                "nominal dimensions replaced the oriented painting bounds");
        const Tag saved = painting.saveNbt();
        require(saved.getString("Motif") == "Fighters" && saved.getByte("Direction") == 1,
                "the painting lost its save format");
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
        const auto *const positionReference = &incoming.getPosition();
        {
            Level temporary("registry-temporary", 1);
            incoming.moveToLevel(temporary);
            incoming.setPosition(Vector3f(1.0f, 71.0f, 13.0f));
        }
        require(!incoming.getLevelEntity(), "destroying a level left an actor with a stale registry");
        require(incoming.getPosition() == Vector3f(1.0f, 71.0f, 13.0f)
                        && &incoming.getPosition() == positionReference,
                "destroying the level lost or invalidated the actor's position");
    }
}

int main() {
    try {
        membershipFollowsTheActor();
        kindTagFollowsTheActor<PlayerComponent>(ActorTypeFlag::PlayerComponent);
        kindTagFollowsTheActor<ItemActorFlagComponent>(ActorTypeFlag::ItemActorFlagComponent);
        kindTagFollowsTheActor<MobFlagComponent>(ActorTypeFlag::MobFlagComponent);
        kindTagFollowsTheActor<PaintingFlagComponent>(ActorTypeFlag::PaintingFlagComponent);
        failedTransferKeepsSource();
        dimensionsFollowTheActor();
        paintingDimensionsFollowTheMotive();
        registryFollowsTheLevel();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
