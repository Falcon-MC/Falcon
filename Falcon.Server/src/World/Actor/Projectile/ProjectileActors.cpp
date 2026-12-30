#include "World/Actor/Projectile/ProjectileActor.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/EntityDataMap.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Movement/ActorCollisionSystem.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClip.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <cmath>
#include <utility>
#include <vector>

FALCON_REGISTER_PROJECTILE(ArrowActor, Arrow, "minecraft:arrow", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(ThrownTridentActor, ThrownTrident, "minecraft:thrown_trident", 0.25f, 0.35f);
FALCON_REGISTER_PROJECTILE(ThrownProjectileActor, Snowball, "minecraft:snowball", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(ThrownProjectileActor, IceBall, "minecraft:ice_ball", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(ThrownProjectileActor, Egg, "minecraft:egg", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(EnderPearlActor, EnderPearl, "minecraft:ender_pearl", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(PotionActor, SplashPotion, "minecraft:splash_potion", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(PotionActor, LingeringPotion, "minecraft:lingering_potion", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(ThrownProjectileActor, ExperienceBottle, "minecraft:xp_bottle", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(FireworksRocketActor, FireworksRocket, "minecraft:fireworks_rocket", 0.25f, 0.25f);
FALCON_REGISTER_PROJECTILE(WitherSkullActor, WitherSkull, "minecraft:wither_skull", 0.15f, 0.15f);
FALCON_REGISTER_PROJECTILE(WitherSkullActor, WitherSkullDangerous, "minecraft:wither_skull_dangerous", 0.15f, 0.15f);
FALCON_REGISTER_PROJECTILE(PickableProjectileActor, Fireball, "minecraft:fireball", 1.0f, 1.0f);
FALCON_REGISTER_PROJECTILE(DefinitionProjectileActor, SmallFireball, "minecraft:small_fireball", 0.31f, 0.31f);
FALCON_REGISTER_PROJECTILE(DefinitionProjectileActor, DragonFireball, "minecraft:dragon_fireball", 0.31f, 0.31f);
FALCON_REGISTER_PROJECTILE(ShulkerBulletActor, ShulkerBullet, "minecraft:shulker_bullet", 0.625f, 0.625f);
FALCON_REGISTER_PROJECTILE(PickableProjectileActor, WindCharge, "minecraft:wind_charge_projectile", 0.3125f, 0.3125f);
FALCON_REGISTER_PROJECTILE(PickableProjectileActor, BreezeWindCharge, "minecraft:breeze_wind_charge_projectile",
                           0.3125f, 0.3125f);
FALCON_REGISTER_PROJECTILE(PickableProjectileActor, LlamaSpit, "minecraft:llama_spit", 0.31f, 0.31f);
FALCON_REGISTER_PROJECTILE(DefinitionProjectileActor, IceBomb, "minecraft:ice_bomb", 0.25f, 0.25f);

namespace {
    const int32_t FIREWORK_DIRECTION_DATA_ID = 17;
    const float FIREWORK_THRUST = 0.03f;
    const float FIREWORK_ACCELERATION = 1.05f;
    const float FIREWORK_BLAST_RADIUS = 5.0f;
}

void ProjectileActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    SizedActor::fillSpawnMetadata(metadata);

    // without them the client gives a projectile the box of a player
    const ActorSize size = getSize();
    EntityDataEntry entry;
    entry.mFormat = EntityDataFormat::Float;
    entry.mId = ActorFlags::WIDTH_DATA_ID;
    entry.mFloatValue = size.mWidth;
    metadata.mEntries.push_back(entry);
    entry.mId = ActorFlags::HEIGHT_DATA_ID;
    entry.mFloatValue = size.mHeight;
    metadata.mEntries.push_back(entry);
}

void FireworksRocketActor::setShotDirection(const Vector3f &direction) {
    mShotDirection = direction;
    setMotion(Vector3f(direction.x * FIREWORK_THRUST, direction.y * FIREWORK_THRUST, direction.z * FIREWORK_THRUST));
}

void FireworksRocketActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    ProjectileActor::fillSpawnMetadata(metadata);
    if (!mShotDirection)
        return;

    EntityDataEntry firework;
    firework.mId = ITEM_DATA_ID;
    firework.mFormat = EntityDataFormat::Nbt;
    firework.mNbtValue = getProjectileData().mFireworkData;
    metadata.mEntries.push_back(std::move(firework));

    EntityDataEntry direction;
    direction.mId = FIREWORK_DIRECTION_DATA_ID;
    direction.mFormat = EntityDataFormat::Vector3f;
    direction.mVector3fValue = *mShotDirection;
    metadata.mEntries.push_back(std::move(direction));
}

bool FireworksRocketActor::moveCrossbowShot(Level &level) {
    if (!mShotDirection)
        return false;

    const Vector3f &direction = *mShotDirection;
    const Vector3f &current = getMotion();
    const Vector3f motion(current.x * FIREWORK_ACCELERATION + direction.x * FIREWORK_THRUST,
                          current.y * FIREWORK_ACCELERATION + direction.y * FIREWORK_THRUST,
                          current.z * FIREWORK_ACCELERATION + direction.z * FIREWORK_THRUST);
    AxisAlignedBB box = ActorPushSystem::boundingBoxOf(*this);
    const ActorMoveResult move = ActorCollisionSystem::move(level, box, motion, 0.0f, false, this);
    const Vector3f position = getPosition();
    setPosition(Vector3f(position.x + move.mMoved.x, position.y + move.mMoved.y, position.z + move.mMoved.z));
    setMotion(Vector3f(move.mCollidedX ? 0.0f : motion.x, move.mCollidedY ? 0.0f : motion.y,
                       move.mCollidedZ ? 0.0f : motion.z));
    ServerNetworkHandler::faceMotion(*this, getMotion());
    return true;
}

void FireworksRocketActor::damageFromCrossbowBlast(ServerNetworkHandler &owner, Level &level) {
    if (!mShotDirection)
        return;

    const Tag *fireworks = getProjectileData().mFireworkData.get("Fireworks");
    const Tag *explosions = fireworks != nullptr && fireworks->isCompound() ? fireworks->get("Explosions") : nullptr;
    if (explosions == nullptr || explosions->getType() != Tag::Type::List
        || explosions->getListType() != Tag::Type::Compound || explosions->getList().empty())
        return;

    const float damage = 5.0f + 2.0f * (float) explosions->getList().size();
    const Vector3f center = getPosition();
    const int64_t rocketId = getUniqueId();
    const int64_t shooterId = getOwnerUniqueId();
    std::vector<std::pair<int64_t, float>> targets;
    const auto collect = [&](const Actor &actor, float height) {
        if (!actor.isAlive() || !actor.isIn(level))
            return;

        const Vector3f &position = actor.getPosition();
        const float dx = position.x - center.x;
        const float dy = position.y - center.y;
        const float dz = position.z - center.z;
        const float distanceSquared = dx * dx + dy * dy + dz * dz;
        if (distanceSquared >= FIREWORK_BLAST_RADIUS * FIREWORK_BLAST_RADIUS)
            return;

        const Vector3f middle(position.x, position.y + height * 0.5f, position.z);
        BlockClipHit hit;
        if (BlockClip::clip(level, center, middle, nullptr, hit))
            return;

        const float scale = std::sqrt(1.0f - std::sqrt(distanceSquared) / FIREWORK_BLAST_RADIUS);
        targets.emplace_back(actor.getUniqueId(), damage * scale);
    };
    owner.forEachPlayerNear(center, FIREWORK_BLAST_RADIUS, [&](ServerPlayer &player) {
        if (player.isSpawned() && !player.isSpectator())
            collect(player, player.getBodyHeight());
    });
    owner.forEachActorNear(center, FIREWORK_BLAST_RADIUS, [&](ServerActor &actor) {
        if (actor.hasKind<MobFlagComponent>())
            collect(actor, actor.getSize().mHeight);
    });

    for (const auto &[id, amount]: targets) {
        if (owner.getActor(rocketId) != this)
            return;
        Actor *target = owner.getEntity(id);
        if (target == nullptr || !target->isIn(level))
            continue;

        Actor *shooter = owner.getEntity(shooterId);
        ActorDamageSource source = ActorDamageSource::environment("death.attack.fireworks", target->getName());
        source.mAttacker = shooter;
        source.fromOrigin(center).withDamager(this).asProjectile();
        if (auto *player = dynamic_cast<ServerPlayer *>(target)) {
            if (shooter == nullptr || !shooter->isPlayer() || shooter == target
                || owner.getWorldFor(*player).getOverworld().getGameRules().getBool("pvp"))
                owner.hurt(*player, amount, source);
        } else if (auto *mob = dynamic_cast<ServerActor *>(target)) {
            mob->hurt(owner, amount, source, 0);
        }
    }
}
