#include "World/Item/FireworkRocketItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM_CUSTOM(
        FireworkRocketItem, 50, [](const std::string &identifier) { return identifier == "minecraft:firework_rocket"; },
        [](const Item &item) -> std::unique_ptr<Item> { return std::make_unique<FireworkRocketItem>(item); });

#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Item/ElytraItem.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Math/MathConstants.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/MovementEffectPacket.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/StartGameTypes.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <utility>

namespace {
    const char *FIREWORK_ACTOR = "minecraft:fireworks_rocket";
    const char *FIREWORKS_TAG = "Fireworks";
    const char *EXPLOSIONS_TAG = "Explosions";
    const char *FLIGHT_TAG = "Flight";
    const char *FIREWORK_COLOR_TAG = "FireworkColor";
    const char *FIREWORK_FADE_TAG = "FireworkFade";
    const char *FIREWORK_FLICKER_TAG = "FireworkFlicker";
    const char *FIREWORK_TRAIL_TAG = "FireworkTrail";
    const char *FIREWORK_TYPE_TAG = "FireworkType";
    const int8_t DEFAULT_FIREWORK_COLOR = 0;
    const int8_t DEFAULT_FIREWORK_TYPE = 3;

    Tag makeDefaultExplosion() {
        Tag explosion = Tag::ofCompound();
        explosion.put(FIREWORK_COLOR_TAG, Tag::ofByteArray({DEFAULT_FIREWORK_COLOR}));
        explosion.put(FIREWORK_FADE_TAG, Tag::ofByteArray({}));
        explosion.putByte(FIREWORK_FLICKER_TAG, 0);
        explosion.putByte(FIREWORK_TRAIL_TAG, 0);
        explosion.putByte(FIREWORK_TYPE_TAG, DEFAULT_FIREWORK_TYPE);
        return explosion;
    }

    Tag buildFireworkData(const ItemStack &item) {
        if (item.mTag.getType() == Tag::Type::Compound) {
            const Tag *existing = item.mTag.get(FIREWORKS_TAG);
            if (existing != nullptr && existing->getType() == Tag::Type::Compound) {
                Tag data = Tag::ofCompound();
                data.put(FIREWORKS_TAG, *existing);
                return data;
            }
        }

        Tag fireworks = Tag::ofCompound();
        fireworks.put(EXPLOSIONS_TAG, Tag::ofList(Tag::Type::Compound, {makeDefaultExplosion()}));
        fireworks.putByte(FLIGHT_TAG, 1);

        Tag data = Tag::ofCompound();
        data.put(FIREWORKS_TAG, std::move(fireworks));
        return data;
    }

    // also how long the rocket carries a glider
    int32_t rollLifetime(const Tag &data) {
        static std::mt19937 generator{std::random_device{}()};
        std::uniform_int_distribution<int32_t> first(0, 5);
        std::uniform_int_distribution<int32_t> second(0, 6);
        const Tag *fireworks = data.get(FIREWORKS_TAG);
        const int32_t flight = fireworks != nullptr && fireworks->isCompound()
                                       ? (int32_t) (uint8_t) fireworks->getByte(FLIGHT_TAG)
                                       : 0;
        return 10 + 10 * flight + first(generator) + second(generator);
    }

    float gaussianDrift() {
        static std::mt19937 generator{std::random_device{}()};
        std::normal_distribution<float> distribution(0.0f, 1.0f);
        return distribution(generator) * 0.001f;
    }
}

FireworkRocketItem::FireworkRocketItem(const Item &base) : Item(base) {}

bool FireworkRocketItem::onUse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    if (!player.getFlags().get(ActorFlag::Gliding) || !ElytraItem::isWearingElytra(player))
        return false;

    ServerActor *rocket = owner.spawnActor(owner.getLevelFor(player), FIREWORK_ACTOR, player.getPosition());
    if (rocket == nullptr)
        return false;

    rocket->setProjectile(true);
    rocket->setOwnerUniqueId(player.getUniqueId());
    rocket->getProjectileData().mFireworkData = buildFireworkData(item);
    const int32_t lifetime = rollLifetime(rocket->getProjectileData().mFireworkData);
    rocket->getProjectileData().mFireworkLifetime = lifetime;
    owner.syncActorFirework(*rocket);
    rocket->getProjectileData().mFireworkAttached = true;

    // the client boosts itself from the input it clicked on, the one after the last received here, but it does
    // not know for how long
    const ServerPlayerMovementComponent &inputs = player.getMovementInputs();
    player.startMovementEffect(owner, MovementEffectType::GlideBoost, lifetime,
                               std::max(inputs.lastReceivedTick(), inputs.lastProcessedTick()));

    owner.playLevelSound(owner.getLevelFor(player), LevelSoundEvent::LAUNCH, player.getPosition(), "minecraft:player");
    player.consumeOneHeldItem();
    return true;
}

bool FireworkRocketItem::onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                      const Vector3i &blockPosition, int32_t face,
                                      const Vector3f &clickPosition) const {
    (void) item;
    (void) clickPosition;

    Vector3f spawnPosition((float) blockPosition.x + 0.5f, (float) blockPosition.y + 0.5f,
                           (float) blockPosition.z + 0.5f);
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

    if (launch(owner, owner.getLevelFor(player), spawnPosition, item) == nullptr)
        return false;

    player.consumeOneHeldItem();
    return true;
}

ServerActor *FireworkRocketItem::launch(ServerNetworkHandler &owner, Level &level, const Vector3f &position,
                                        const ItemStack &item) {
    ServerActor *rocket = owner.spawnActor(level, FIREWORK_ACTOR, position);
    if (rocket == nullptr)
        return nullptr;

    rocket->setProjectile(true);
    rocket->setMotion(Vector3f(gaussianDrift(), 0.05f, gaussianDrift()));
    rocket->getProjectileData().mFireworkData = buildFireworkData(item);
    rocket->getProjectileData().mFireworkLifetime = rollLifetime(rocket->getProjectileData().mFireworkData);
    owner.syncActorFirework(*rocket);

    owner.playLevelSound(level, LevelSoundEvent::LAUNCH, position);
    return rocket;
}

ServerActor *FireworkRocketItem::shoot(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                       float yawOffset) {
    Level &level = owner.getLevelFor(player);
    const Vector3f position = player.getEyePosition();
    const Vector3f &rotation = player.getRotation();
    const float pitch = rotation.x * MathConstants::DEGREES_TO_RADIANS_F;
    const float yaw = (rotation.y + yawOffset) * MathConstants::DEGREES_TO_RADIANS_F;
    const Vector3f direction(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    ServerActor *rocket = owner.spawnActor(level, FIREWORK_ACTOR, position, [&](ServerActor &actor) {
        static_cast<FireworksRocketActor &>(actor).setShotDirection(direction);
        const Vector3f motion = actor.getMotion();
        actor.setMotion(Vector3f(motion.x + gaussianDrift(), motion.y + gaussianDrift(), motion.z + gaussianDrift()));
        owner.faceMotion(actor, actor.getMotion());
        actor.setOwnerUniqueId(player.getUniqueId());
        ProjectileData &data = actor.getProjectileData();
        data.mFireworkData = item.mTag.isCompound() ? item.mTag : Tag::ofCompound();
        data.mFireworkLifetime = rollLifetime(data.mFireworkData);
    });
    if (rocket == nullptr || !owner.allowProjectileLaunch(*rocket, &player))
        return nullptr;

    owner.playLevelSound(level, LevelSoundEvent::LAUNCH, position);
    return rocket;
}
