#include "World/Item/ThrowableItem.h"

#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"

#include "World/Item/ItemClassRegistry.h"
#include "World/Level/Block/DispenseSource.h"

#include <utility>

namespace {
    struct ThrowableDefinition {
        const char *mIdentifier;
        // empty: the item's minecraft:projectile
        const char *mProjectile;
        ThrowableItem::DispenseMode mDispenseMode;
    };

    using Mode = ThrowableItem::DispenseMode;

    // snowball, egg, experience bottle and ice bomb; the ender pearl keeps its own dispense; ice ball and wind charge
    // are items made of components: their minecraft:throwable launch power scales the projectile's
    const ThrowableDefinition THROWABLES[] = {
            {"minecraft:ice_ball", "", Mode::ShootWithClick},
            {"minecraft:snowball", "minecraft:snowball", Mode::Shoot},
            {"minecraft:egg", "minecraft:egg", Mode::Shoot},
            {"minecraft:ender_pearl", "minecraft:ender_pearl", Mode::None},
            {"minecraft:experience_bottle", "minecraft:xp_bottle", Mode::Shoot},
            {"minecraft:wind_charge", "", Mode::ShootWithClick},
            {"minecraft:ice_bomb", "minecraft:ice_bomb", Mode::Shoot}};

    const ThrowableDefinition *findThrowable(const std::string &identifier) {
        for (const ThrowableDefinition &definition: THROWABLES) {
            if (identifier == definition.mIdentifier)
                return &definition;
        }

        return nullptr;
    }
}

FALCON_REGISTER_ITEM_CUSTOM(
        ThrowableItem, 10, [](const std::string &identifier) { return findThrowable(identifier) != nullptr; },
        [](const Item &item) -> std::unique_ptr<Item> {
            const ThrowableDefinition *definition = findThrowable(item.getIdentifier());
            const auto *projectile = item.getComponent<ProjectileItemComponent>();
            return std::make_unique<ThrowableItem>(
                    item, projectile == nullptr ? definition->mProjectile : projectile->getProjectileType(),
                    definition->mDispenseMode);
        });

ThrowableItem::ThrowableItem(const Item &base, std::string entityIdentifier, DispenseMode dispenseMode)
        : Item(base), mEntityIdentifier(std::move(entityIdentifier)), mLaunchPower(1.0f), mDispenseMode(dispenseMode) {
    if (const auto *throwable = base.getComponent<ThrowableItemComponent>())
        mLaunchPower = throwable->getLaunchPower();
}

bool ThrowableItem::onUse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    if (player.hasItemCooldown(item, owner.getCurrentTick()))
        return true;

    ServerActor *projectile = owner.spawnProjectile(player, mEntityIdentifier, mLaunchPower,
                                                    ServerNetworkHandler::THROWN_PROJECTILE_DROP);
    if (projectile == nullptr)
        return false;

    owner.playLevelSound(owner.getLevelFor(player), LevelSoundEvent::THROW, player.getPosition(), "minecraft:player");

    player.startItemCooldown(item, owner.getCurrentTick());
    player.consumeOneHeldItem();
    return true;
}

bool ThrowableItem::dispense(const DispenseSource &source) const {
    if (mDispenseMode == DispenseMode::None)
        return false;

    if (_shootFrom(source) == nullptr)
        return false;

    source.removeOne();
    if (mDispenseMode == DispenseMode::ShootWithClick)
        source.playClick();
    source.broadcastShootEvent(DispenseSource::LEVEL_EVENT_SHOOT);
    return true;
}

// the facing side, 0.1 up
ServerActor *ThrowableItem::_shootFrom(const DispenseSource &source) const {
    Vector3f direction = source.getFacingVector();
    direction.y += 0.1f;
    return source.mOwner.spawnDispensedProjectile(source.mLevel, mEntityIdentifier, source.mPosition, direction);
}
