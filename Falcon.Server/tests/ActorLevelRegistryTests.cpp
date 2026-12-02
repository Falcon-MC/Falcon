#include "World/Actor/Actor.h"
#include "World/Actor/Component/ActorComponent.h"
#include "World/Level/Level.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <iostream>
#include <stdexcept>
#include <utility>

namespace {
    class TestActor final : public Actor {
    public:
        using Actor::Actor;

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
            TestActor actor(10);
            actor.setUniqueId(20);
            require(!actor.getLevelEntity(), "a detached actor has a registry entity");

            actor.moveToLevel(overworld);
            const entt::handle first = actor.getLevelEntity();
            require(first && first.registry() == &overworld.getActorRegistry()
                            && first.get<ActorComponent>().mActor == &actor,
                    "the actor did not join the overworld registry");
            actor.moveToLevel(overworld);
            require(actor.getLevelEntity() == first, "reentering the same level replaced the entity");

            actor.moveToLevel(nether);
            const entt::const_handle transferred = std::as_const(actor).getLevelEntity();
            require(!first && transferred && transferred.registry() == &nether.getActorRegistry()
                            && transferred.get<ActorComponent>().mActor == &actor,
                    "the actor was not transferred between registries");
            require(actor.getRuntimeId() == 10 && actor.getUniqueId() == 20
                            && actor.getWorldId() == 2 && actor.getDimension() == DimensionType::Nether,
                    "the transfer changed an external id or selected the wrong dimension");
            netherEntity = transferred.entity();
        }
        require(!nether.getActorRegistry().valid(netherEntity), "the actor's entity survived destruction");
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
        }
        require(!incoming.getLevelEntity(), "destroying a level left an actor with a stale registry");
    }
}

int main() {
    try {
        membershipFollowsTheActor();
        registryFollowsTheLevel();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
