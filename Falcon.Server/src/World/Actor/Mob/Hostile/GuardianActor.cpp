#include "World/Actor/Mob/Hostile/GuardianActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Component/CanSeeInvisibleFlagComponent.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

FALCON_REGISTER_ACTOR(GuardianActor, GuardianActor::IDENTIFIER);

GuardianActor::GuardianActor(uint64_t runtimeId, const std::string &identifier) : HostileActor(runtimeId, identifier) {
    _entity().emplace<CanSeeInvisibleFlagComponent>();
}
