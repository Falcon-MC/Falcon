#include "World/Actor/Movement/Systems/WaterTravelSystem.h"
#include "Protocol/Packets/MovementEffectPacket.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"

#include <algorithm>

using namespace MovementPhysics;

namespace {
    constexpr float DOLPHIN_SWIM_MULTIPLIER = 2.0f;
}

void WaterTravelSystem::tick(PlayerMovementContext &context) {
    auto &state = context.state;
    auto &abilities = context.abilities;
    auto &travel = context.travel;

    const ItemStack &boots = context.player.getInventory().getArmor(PlayerInventory::ARMOR_FEET);
    if (context.waterTravel.active) {
        const float level = (float) std::clamp(ItemEnchantments::getLevel(boots, EnchantmentIds::DEPTH_STRIDER), 0, 3);
        travel.acceleration = std::max(0.0f, context.player.getAttributes().get("minecraft:underwater_movement"));
        travel.friction = abilities.sprinting ? 0.9f : 0.8f;
        // next to a dolphin, depth strider only raises the boost, on the ground or not
        if (abilities.swimming
            && context.player.hasMovementEffect(MovementEffectType::DolphinBoost, context.input.getPacket().mTick)) {
            travel.acceleration *= DOLPHIN_SWIM_MULTIPLIER * (level / 3.0f * 0.3f + 0.7f);
            return;
        }

        const float depth = level * (state.onGround ? 1.0f : 0.5f);
        const float movement = std::max(0.0f, context.player.getAttributes().get("minecraft:movement"))
                               * (abilities.sprinting ? SPRINT_SPEED_MULTIPLIER : 1.0f);
        travel.acceleration += (movement - travel.acceleration) * depth / 3.0f;
        travel.friction += depth / 3.0f * (0.54600006f - travel.friction);
    }
}
