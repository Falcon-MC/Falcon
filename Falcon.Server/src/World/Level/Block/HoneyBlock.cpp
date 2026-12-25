#include "World/Level/Block/HoneyBlock.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Actor.h"
#include "World/Actor/Component/LiquidFlagComponents.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Level.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>

FALCON_REGISTER_BLOCK(HoneyBlock, 185);

namespace {
    // the sides stop a little under the top
    const float SIDE_TOP = 0.9375f;
    const float SIDE_HALF_WIDTH = 0.43125f;
    const float DEFAULT_WIDTH = 0.6f;
    const char *const SLIDE_SOUND = "land";
    const int32_t SLIDE_SOUND_INTERVAL = 10;
}

bool HoneyBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:honey_block";
}

void HoneyBlock::onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                               const BlockState &state) const {
    const entt::handle entity = actor.getLevelEntity();
    if (entity && entity.all_of<WasInWaterFlagComponent>())
        return;

    Vector3f motion = actor.getMotion();
    // a player's own movement slides it
    if (!actor.isPlayer()) {
        motion = Vector3f(motion.x * MovementPhysics::HONEY_HORIZONTAL_SLIDE,
                          std::max(MovementPhysics::HONEY_MAX_FALL, motion.y),
                          motion.z * MovementPhysics::HONEY_HORIZONTAL_SLIDE);
        actor.setMotion(motion);
    }

    const Vector3f feet = actor.getPosition();
    if (motion.y >= 0.0f || feet.y > (float) position.y + SIDE_TOP)
        return;

    const ServerActor *serverActor = dynamic_cast<const ServerActor *>(&actor);
    const float width = serverActor == nullptr ? DEFAULT_WIDTH : serverActor->getSize().mWidth;
    const float side = width * 0.5f + SIDE_HALF_WIDTH;
    if (std::fabs((float) position.x + 0.5f - feet.x) <= side && std::fabs((float) position.z + 0.5f - feet.z) <= side)
        return;

    actor.resetFallDistance();
    if (serverActor != nullptr && !actor.isOnGround() && serverActor->getLifetimeTicks() % SLIDE_SOUND_INTERVAL == 0)
        owner.playBlockSound(owner.getLevelFor(actor), SLIDE_SOUND, feet, state.getHash(), actor.getIdentifier());
}
