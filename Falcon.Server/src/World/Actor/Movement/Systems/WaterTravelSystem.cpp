#include "World/Actor/Movement/Systems/WaterTravelSystem.h"
#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/Neutral/DolphinActor.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"

#include <algorithm>

using namespace MovementPhysics;

namespace {
    constexpr float DOLPHIN_RANGE = 9.0f;
    constexpr float DOLPHIN_SWIM_MULTIPLIER = 2.0f;

    bool hasDolphinBoost(PlayerMovementContext &context) {
        const Vector3f &position = context.state.start;
        bool nearby = false;
        context.owner.forEachActorNear(position, DOLPHIN_RANGE, [&](ServerActor &actor) {
            if (nearby || dynamic_cast<DolphinActor *>(&actor) == nullptr || !actor.isAlive()
                || !actor.sharesLevelWith(context.player))
                return;
            const Vector3f &dolphin = actor.getPosition();
            nearby = VectorMath::distanceSquared(position, dolphin) <= DOLPHIN_RANGE * DOLPHIN_RANGE
                     && LiquidBlocksFetch::at(context.level, dolphin).water;
        });
        return nearby;
    }
}

void WaterTravelSystem::tick(PlayerMovementContext &context) {
    auto &state = context.state;
    auto &abilities = context.abilities;
    auto &travel = context.travel;

    const ItemStack &boots = context.player.getInventory().getArmor(PlayerInventory::ARMOR_FEET);
    if (context.waterTravel.active) {
        const float depth = (float) std::clamp(ItemEnchantments::getLevel(boots, EnchantmentIds::DEPTH_STRIDER), 0, 3)
                            * (state.onGround ? 1.0f : 0.5f);
        const float movement = std::max(0.0f, context.player.getAttributes().get("minecraft:movement"))
                               * (abilities.sprinting ? SPRINT_SPEED_MULTIPLIER : 1.0f);
        travel.acceleration = std::max(0.0f, context.player.getAttributes().get("minecraft:underwater_movement"));
        travel.acceleration += (movement - travel.acceleration) * depth / 3.0f;
        if (abilities.sprinting && abilities.swimming && hasDolphinBoost(context))
            travel.acceleration *= DOLPHIN_SWIM_MULTIPLIER;
        travel.friction = abilities.sprinting ? 0.9f : 0.8f;
        travel.friction += depth / 3.0f * (0.54600006f - travel.friction);
    }
}
