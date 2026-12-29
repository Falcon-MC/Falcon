#include "World/Item/SpawnEggItem.h"

#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemDefinition.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/MobSpawnerBlockActor.h"
#include "World/Level/Block/Actor/TrialSpawnerBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/DispenseSource.h"
#include "World/Level/Block/LiquidProperties.h"
#include "World/Level/Block/TrialSpawnerBlock.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include "World/Item/ItemClassRegistry.h"

#include <cmath>
#include <string>
#include <utility>

namespace {
    const std::string SPAWN_EGG_SUFFIX = "_spawn_egg";
    const char *const MOB_SPAWNER = "minecraft:mob_spawner";
    const char *const DISPLAY_TAG = "display";
    const char *const NAME_TAG = "Name";
    const float PLAYER_HALF_WIDTH = 0.3f;
    const float FACING_OFFSET_DEGREES = 90.0f;
    const float RADIANS_TO_DEGREES = 57.295776f;
    const float MIN_FACING_DISTANCE_SQUARED = 0.00000011920929f;

    // eggs named after a mob whose actor identifier differs
    const std::pair<const char *, const char *> EGG_ACTOR_ALIASES[] = {
            {"minecraft:villager", "minecraft:villager_v2"},
            {"minecraft:zombie_villager", "minecraft:zombie_villager_v2"},
            {"minecraft:evoker", "minecraft:evocation_illager"},
            {"minecraft:tropical_fish", "minecraft:tropicalfish"},
    };

    std::string resolveSpawnedActor(const std::string &identifier) {
        for (const auto &alias: EGG_ACTOR_ALIASES) {
            if (identifier == alias.first)
                return alias.second;
        }
        return identifier;
    }

    // the client turns the mob toward the player, measured from the player's box corner
    float yawTowards(const ServerPlayer &player, const Vector3f &spawnPosition) {
        const Vector3f &position = player.getPosition();
        const float dx = position.x - PLAYER_HALF_WIDTH - spawnPosition.x;
        const float dz = position.z - PLAYER_HALF_WIDTH - spawnPosition.z;
        if (dx * dx + dz * dz <= MIN_FACING_DISTANCE_SQUARED)
            return 0.0f;
        return std::atan2(dz, dx) * RADIANS_TO_DEGREES - FACING_OFFSET_DEGREES;
    }

    std::string customNameOf(const ItemStack &item) {
        // an item without user data carries an end tag
        if (!item.mTag.isCompound())
            return std::string();
        const Tag *display = item.mTag.get(DISPLAY_TAG);
        if (display == nullptr || !display->isCompound())
            return std::string();
        return display->getString(NAME_TAG, std::string());
    }

    bool spawnNamed(ServerNetworkHandler &owner, Level &level, const ItemStack &item, const std::string &identifier,
                    const Vector3f &position, float yaw, const std::string &event = {}) {
        const std::string name = customNameOf(item);
        const auto configure = [&](ServerActor &actor) {
            actor.setRotation(Vector3f(0.0f, yaw, yaw));
            if (!name.empty())
                actor.setNameTag(name);
        };
        ServerActor *spawned = owner.spawnActor(level, identifier, position, configure, event);
        if (spawned == nullptr)
            return false;
        if (!name.empty())
            owner.sendActorNameTag(*spawned);
        return true;
    }

    bool canPlaceEntity(const CustomItemDefinition &placer) {
        const std::string &identifier = placer.mPlacerEntity;
        return placer.mHasEntityPlacer
               && (EntityDefinitions::find(identifier) != nullptr
                   || CustomContentRegistry::getInstance().getActorDefinition(identifier) != nullptr
                   || ActorClassRegistry::getPrototype(identifier) != nullptr);
    }

    void setSpawnerEntity(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                          const std::string &identifier) {
        auto &spawner = level.getBlockActors().getOrCreate<MobSpawnerBlockActor>(position);
        spawner.setEntityIdentifier(identifier);
        BlockActionHandler::broadcastBlockActorData(owner, level, spawner);
    }
}

FALCON_REGISTER_ITEM_CUSTOM(
        SpawnEggItem, 90,
        [](const std::string &identifier) {
            return identifier.size() > SPAWN_EGG_SUFFIX.size()
                   && identifier.compare(identifier.size() - SPAWN_EGG_SUFFIX.size(), SPAWN_EGG_SUFFIX.size(),
                                         SPAWN_EGG_SUFFIX)
                              == 0;
        },
        [](const Item &item) -> std::unique_ptr<Item> { return std::make_unique<SpawnEggItem>(item); });

SpawnEggItem::SpawnEggItem(const Item &base) : Item(base) {}

std::string SpawnEggItem::spawnedActorOf(const std::string &itemIdentifier) {
    if (itemIdentifier.size() <= SPAWN_EGG_SUFFIX.size()
        || itemIdentifier.compare(itemIdentifier.size() - SPAWN_EGG_SUFFIX.size(), SPAWN_EGG_SUFFIX.size(),
                                  SPAWN_EGG_SUFFIX)
                   != 0)
        return std::string();
    return resolveSpawnedActor(itemIdentifier.substr(0, itemIdentifier.size() - SPAWN_EGG_SUFFIX.size()));
}

std::string SpawnEggItem::eggOf(const std::string &actorIdentifier) {
    for (const auto &alias: EGG_ACTOR_ALIASES) {
        if (actorIdentifier == alias.second)
            return alias.first + SPAWN_EGG_SUFFIX;
    }
    return actorIdentifier + SPAWN_EGG_SUFFIX;
}

bool SpawnEggItem::onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const {
    (void) clickPosition;

    if (item.mDefinition == nullptr)
        return false;

    const std::string entityIdentifier = spawnedActorOf(item.mDefinition->getIdentifier());
    if (entityIdentifier.empty())
        return false;

    // an egg used on a spawner sets its mob instead of spawning one
    Level &level = owner.getLevelFor(player);
    const BlockState *clicked = level.peekBlockPtr(blockPosition.x, blockPosition.y, blockPosition.z);
    if (clicked != nullptr && clicked->mName == MOB_SPAWNER) {
        setSpawnerEntity(owner, level, blockPosition, entityIdentifier);
        player.consumeOneHeldItem();
        return true;
    }

    if (clicked != nullptr && TrialSpawnerBlock::matches(clicked->mName)) {
        auto &spawner = level.getBlockActors().getOrCreate<TrialSpawnerBlockActor>(blockPosition);
        if (spawner.configureFromSpawnEgg(owner, entityIdentifier)) {
            player.consumeOneHeldItem();
            return true;
        }
    }

    Vector3f spawnPosition((float) blockPosition.x + 0.5f, (float) blockPosition.y, (float) blockPosition.z + 0.5f);
    switch (face) {
        case 0:
            spawnPosition.y -= 1.0f;
            break;
        case 1:
            spawnPosition.y += 1.0f;
            break;
        case 2:
            spawnPosition.z -= 1.0f;
            break;
        case 3:
            spawnPosition.z += 1.0f;
            break;
        case 4:
            spawnPosition.x -= 1.0f;
            break;
        case 5:
            spawnPosition.x += 1.0f;
            break;
        default:
            spawnPosition.y += 1.0f;
            break;
    }

    const float yaw = yawTowards(player, spawnPosition);
    if (!spawnNamed(owner, level, item, entityIdentifier, spawnPosition, yaw))
        return false;

    player.consumeOneHeldItem();
    return true;
}

bool SpawnEggItem::useEntityPlacer(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                   const CustomItemDefinition &placer, const Vector3i &position,
                                   const BlockState &block, const Vector3f &spawnPosition) {
    if (!placer.mEntityPlacerUseOn.matches(block) || !canPlaceEntity(placer)
        || (LiquidProperties::of(block).isLiquid() && !placer.mLiquidClipped))
        return false;

    Level &level = owner.getLevelFor(player);
    if (placer.mPlacerCanSetSpawner && block.mName == MOB_SPAWNER) {
        const std::string &identifier = placer.mPlacerEntity;
        const std::string &event = placer.mPlacerSpawnEvent;
        setSpawnerEntity(owner, level, position, event.empty() ? identifier : identifier + "<" + event + ">");
        player.consumeOneHeldItem();
        return true;
    }

    if (spawnPosition.y < (float) level.getMinY() || spawnPosition.y > (float) level.getMaxY()
        || !spawnNamed(owner, level, item, placer.mPlacerEntity, spawnPosition, yawTowards(player, spawnPosition),
                       placer.mPlacerSpawnEvent))
        return false;

    player.consumeOneHeldItem();
    return true;
}

bool SpawnEggItem::dispense(const DispenseSource &source) const {
    const ItemStack &item = source.getItem();
    const std::string identifier = spawnedActorOf(item.mDefinition->getIdentifier());
    if (identifier.empty())
        return false;

    const ActorSize size = ActorClassRegistry::getSize(identifier);
    const Vector3f direction = source.getFacingVector();
    const Vector3i &block = source.mBlockPosition;
    const float horizontalReach = (1.0f + size.mWidth) * 0.5f;
    const float verticalReach = (1.0f + size.mHeight) * 0.5f;
    const float feetOffset = source.mFace <= 1 ? size.mHeight * 0.5f : 0.0f;
    const Vector3f spawn((float) block.x + 0.5f + direction.x * horizontalReach,
                         (float) block.y + 0.5f + direction.y * verticalReach - feetOffset,
                         (float) block.z + 0.5f + direction.z * horizontalReach);
    if (!spawnNamed(source.mOwner, source.mLevel, item, identifier, spawn, 0.0f))
        return false;

    source.removeOne();
    source.playClick();
    source.mLevel.postGameEvent(GameEvents::ENTITY_PLACE, spawn);
    return true;
}

bool SpawnEggItem::dispenseEntityPlacer(const DispenseSource &source, const CustomItemDefinition &placer,
                                        const Vector3i &front) {
    if (!canPlaceEntity(placer))
        return false;

    const BlockState *ahead = source.mLevel.peekBlockPtr(front.x, front.y, front.z);
    if (ahead == nullptr)
        return false;

    const CustomEntityPlacerFilter &filter = placer.mEntityPlacerDispenseOn;
    bool onSupportBelow = false;
    // a restricted placer can see a matching support under an air block in front
    if (!filter.mAnyBlock && ahead->mName == BlockNames::AIR) {
        const BlockState *below = source.mLevel.peekBlockPtr(front.x, front.y - 1, front.z);
        onSupportBelow = below != nullptr && filter.matches(*below);
    }
    if (!onSupportBelow && !filter.matches(*ahead))
        return false;

    static constexpr float OFFSETS[6][3] = {{0.5f, 2.0f, 0.5f}, {0.5f, 2.3f, 0.5f}, {0.5f, 2.0f, 0.375f},
                                             {0.5f, 2.0f, 0.625f}, {0.375f, 1.7f, 0.5f}, {0.625f, 2.0f, 0.5f}};
    static constexpr float YAW[] = {0.0f, 0.0f, -90.0f, 90.0f, 180.0f, 0.0f};
    const float *offset = OFFSETS[source.mFace];
    const Vector3f spawn((float) front.x + offset[0], (float) (front.y - (onSupportBelow ? 1 : 0)) + offset[1],
                         (float) front.z + offset[2]);
    if (!spawnNamed(source.mOwner, source.mLevel, source.getItem(), placer.mPlacerEntity, spawn, YAW[source.mFace],
                    placer.mPlacerSpawnEvent))
        return false;

    source.removeOne();
    source.playClick();
    source.mLevel.postGameEvent(GameEvents::ENTITY_PLACE, spawn);
    return true;
}
