#include "World/Item/TridentItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM_CUSTOM(
        TridentItem, 62, [](const std::string &identifier) { return identifier == "minecraft:trident"; },
        [](const Item &item) -> std::unique_ptr<Item> { return std::make_unique<TridentItem>(item); });

#include "World/Actor/ServerActor.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/Systems/PrecipitationSystem.h"
#include "Core/Math/MathConstants.h"
#include "World/Level/Level.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/RangedWeaponHelpers.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"

#include <algorithm>
#include <cmath>

using namespace RangedWeaponHelpers;

namespace {
    const char *TRIDENT_ACTOR = "minecraft:thrown_trident";

    const int32_t TRIDENT_MINIMUM_TICKS = 10;
    // Compensate for water drag on the tick the player leaves the ground.
    const float RIPTIDE_WET_GROUND_FACTOR = 0.98f / 0.8f;
}

TridentItem::TridentItem(const Item &base) : Item(base) {}

bool TridentItem::applyRiptide(ServerNetworkHandler &owner, ServerPlayer &player, int32_t level) const {
    if (player.isRiding())
        return false;

    Level &world = owner.getLevelFor(player);
    // A spin in movement input runs after simulation but before the move is committed.
    const bool moving = player.hasPendingMove();
    const Vector3f feet = moving && player.hasSimulatedPosition() ? player.getSimulatedPosition() : player.getPosition();
    const bool inWater = LiquidBlocksFetch::at(world, feet).water;
    // A slab or farmland can cover the feet in the height map while rain still hits the player's head.
    const Vector3i at((int32_t) std::floor(feet.x), (int32_t) std::floor(feet.y), (int32_t) std::floor(feet.z));
    const Vector3i head(at.x, (int32_t) std::floor(feet.y + player.getEyeHeight()), at.z);
    if (!inWater && !PrecipitationSystem::isRainingOn(world, at) && !PrecipitationSystem::isRainingOn(world, head))
        return false;

    const Vector3f rotation = moving ? player.getPendingMoveRotation() : player.getRotation();
    const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
    const float yaw = rotation.y * MathConstants::DEGREES_TO_RADIANS_F;

    float x = -MovementPhysics::mojangSin(yaw) * MovementPhysics::mojangCos(pitch);
    float y = -MovementPhysics::mojangSin(pitch);
    float z = MovementPhysics::mojangCos(yaw) * MovementPhysics::mojangCos(pitch);
    const float length = std::sqrt(x * x + y * y + z * z);
    if (length <= 0.0f)
        return false;

    const float strength = 3.0f * ((1.0f + (float) level) / 4.0f);
    x *= strength / length;
    y *= strength / length;
    z *= strength / length;

    const bool grounded = moving && player.hasSimulatedGround() ? player.isSimulatedOnGround() : player.isOnGround();
    const Vector3f motion = player.getVelocityToPush();
    float vertical = motion.y + y;
    if (grounded && inWater)
        vertical = motion.y + y * RIPTIDE_WET_GROUND_FACTOR;
    else if (grounded) {
        vertical += MovementPhysics::GRAVITY;
        // A flat launch in rain needs clearance. Cancelling gravity alone leaves the player on the floor.
        if (y >= 0.0f)
            vertical = std::max(MovementPhysics::JUMP_VELOCITY, vertical);
    }
    player.applyServerMotion(owner, Vector3f(motion.x + x, vertical, motion.z + z));

    player.startSpinAttack(owner);

    const char *sound = level >= 3 ? LevelSoundEvent::TRIDENT_RIPTIDE_3
                                   : (level == 2 ? LevelSoundEvent::TRIDENT_RIPTIDE_2
                                                 : LevelSoundEvent::TRIDENT_RIPTIDE_1);
    owner.playLevelSound(owner.getLevelFor(player), sound, player.getPosition(), "minecraft:player");

    if (hasFiniteResources(player))
        owner.damagePlayerHeldItem(player, 1);

    return true;
}

bool TridentItem::onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    (void) owner;
    (void) player;
    (void) item;
    return true;
}

ItemReleaseResult TridentItem::onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                           int32_t elapsedTicks) const {
    const int32_t riptide = ItemEnchantments::getLevel(item, EnchantmentIds::RIPTIDE);
    if (riptide > 0) {
        if (elapsedTicks < TRIDENT_MINIMUM_TICKS)
            return ItemReleaseResult::Stopped;
        return applyRiptide(owner, player, riptide) ? ItemReleaseResult::Completed : ItemReleaseResult::Stopped;
    }

    // the game throws it at its full power once drawn long enough, the draw time does not scale it
    if (elapsedTicks < TRIDENT_MINIMUM_TICKS)
        return ItemReleaseResult::Stopped;

    ServerActor *trident = owner.spawnProjectile(player, TRIDENT_ACTOR);
    if (trident == nullptr)
        return ItemReleaseResult::Stopped;

    ProjectileData &data = trident->getProjectileData();
    data.mLoyaltyLevel = ItemEnchantments::getLevel(item, EnchantmentIds::LOYALTY);
    data.mImpalingLevel = ItemEnchantments::getLevel(item, EnchantmentIds::IMPALING);
    // channeling turns on the trident's lightning, as the script component shows it
    if (ItemEnchantments::getLevel(item, EnchantmentIds::CHANNELING) > 0)
        trident->getProjectileComponent().mLightning = true;
    // the glint of the item, on the way too
    trident->getFlags().set(ActorFlag::Enchanted, !ItemEnchantments::read(item).empty());
    data.mPickupItem = item;
    data.mPickupItem.mCount = 1;
    data.mFavoredSlot = player.getInventory().getSelectedSlot();

    owner.playLevelSound(owner.getLevelFor(player), LevelSoundEvent::TRIDENT_THROW, player.getPosition(),
                         "minecraft:player");

    if (hasFiniteResources(player)) {
        PlayerInventory &inventory = player.getInventory();
        ItemStack held = inventory.getItemInHand();
        held.mCount -= 1;
        if (held.mCount <= 0)
            inventory.setItemInHand(ItemStack::air());
        else
            inventory.setItemInHand(std::move(held));

        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    }

    return ItemReleaseResult::Completed;
}
