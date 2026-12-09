#include "World/Actor/Mob/Component/MobTeleport.h"

#include "Core/Math/Vector3i.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Level.h"
#include "World/Level/LevelSoundEventIds.h"
#include "World/Level/Particle/TeleportTrailParticle.h"
#include "World/Level/Vibration/GameEvent.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <string>

namespace {
    // brighter than this counts as daylight, when the sky is in view
    const float DAYLIGHT_BRIGHTNESS = 0.5f;
    const float MAX_LIGHT = 15.0f;
    // tries at a spot away from a projectile; a random teleport has one
    const int32_t DODGE_ATTEMPTS = 64;
    const float EYE_HEIGHT_RATIO = 0.85f;
    // families the game leaves out when a definition has no projectile_filter
    const char *const UNDODGED_FAMILIES[] = {"splash_potion", "lingering_potion", "snowball", "xp_bottle"};

    std::mt19937 &teleportRandom() {
        static std::mt19937 generator{std::random_device{}()};
        return generator;
    }

    float nextFloat() {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(teleportRandom());
    }

    float brightnessAt(Level &level, const Vector3i &block) {
        const int32_t sky = level.hasSkyLight()
                                    ? level.getSkyLightAt(block.x, block.y, block.z) - level.getSkyLightSubtracted()
                                    : 0;
        const int32_t light = std::max(sky, level.getBlockLightAt(block.x, block.y, block.z));
        return (float) std::max(0, light) / MAX_LIGHT;
    }

    bool hasLiquid(Level &level, const AxisAlignedBB &box) {
        for (int32_t x = (int32_t) std::floor(box.mMinX); x <= (int32_t) std::floor(box.mMaxX); ++x) {
            for (int32_t y = (int32_t) std::floor(box.mMinY); y <= (int32_t) std::floor(box.mMaxY); ++y) {
                for (int32_t z = (int32_t) std::floor(box.mMinZ); z <= (int32_t) std::floor(box.mMaxZ); ++z) {
                    const LiquidInfo liquid = level.getLiquidInfo(x, y, z);
                    if (liquid.water || liquid.lava)
                        return true;
                }
            }
        }
        return false;
    }

    // the game drops the spot onto the first block below with a collision, then wants the box free there, and dry
    // unless can_teleport_into_liquid
    bool teleportTo(ServerNetworkHandler &owner, MobActor &mob, const EntityDefinitions::Teleport &teleport,
                    const Vector3f &target) {
        Level &level = owner.getLevelFor(mob);
        const int32_t x = (int32_t) std::floor(target.x);
        int32_t y = (int32_t) std::floor(target.y);
        const int32_t z = (int32_t) std::floor(target.z);
        if (y <= level.getMinY())
            return false;

        while (true) {
            const BlockState *below = level.peekBlockPtr(x, y - 1, z);
            if (below == nullptr)
                return false;
            if (BlockShape::hasCollision(*below, &mob))
                break;
            if (--y <= level.getMinY())
                return false;
        }

        const Vector3f from = mob.getPosition();
        const Vector3f destination(target.x, (float) y, target.z);
        const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob).offset(
                destination.x - from.x, destination.y - from.y, destination.z - from.z);
        if (!level.getCollisionBoxes(box, &mob).empty() || (!teleport.mIntoLiquid && hasLiquid(level, box)))
            return false;

        mob.getNavigation().stop(mob);
        mob.teleport(destination);
        owner.broadcastActorMove(mob, true);
        // the trail ends in the middle of the landing block, not at the mob's own spot in it
        level.addParticle(TeleportTrailParticle(from, Vector3f((float) x + 0.5f, (float) y + 0.5f, (float) z + 0.5f),
                                                box.mMaxX - box.mMinX, box.mMaxY - box.mMinY));
        level.postGameEvent(GameEvents::TELEPORT, from, &mob);
        if (!mob.getFlags().get(ActorFlag::Silent) && teleport.mSound != LevelSoundEventIds::UNDEFINED) {
            const std::string sound = LevelSoundEventIds::nameOf(teleport.mSound);
            owner.playLevelSound(level, sound, from, mob.getIdentifier());
            owner.playLevelSound(level, sound, destination, mob.getIdentifier());
        }
        return true;
    }

    Vector3f randomSpot(const MobActor &mob, const Vector3f &cube) {
        const Vector3f position = mob.getPosition();
        const float x = (nextFloat() - 0.5f) * cube.x;
        const float y = (nextFloat() - 0.5f) * cube.y;
        const float z = (nextFloat() - 0.5f) * cube.z;
        return Vector3f(position.x + x, position.y + y, position.z + z);
    }

    bool dodges(ServerNetworkHandler &owner, const MobActor &mob, const EntityDefinitions::Teleport &teleport,
                const ServerActor &projectile) {
        if (teleport.mProjectileFilter != nullptr)
            return EntityFilter::test(*teleport.mProjectileFilter, owner, mob, &projectile);
        for (const char *family: UNDODGED_FAMILIES) {
            if (EntityFilter::hasFamily(projectile, family))
                return false;
        }
        return true;
    }

    float eyeHeightOf(const Actor &actor) {
        if (const auto *player = dynamic_cast<const ServerPlayer *>(&actor))
            return player->getEyeHeight();
        if (const auto *server = dynamic_cast<const ServerActor *>(&actor))
            return server->getSize().mHeight * EYE_HEIGHT_RATIO;
        return 0.0f;
    }
}

// daylight under open sky, else darkness, may send it off; a far target pulls it closer; else the timer runs
void MobTeleport::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *teleport = mob._fields<EntityDefinitions::Teleport>(EntityDefinitions::ComponentId::Teleport);
    if (teleport == nullptr || !mob.isAlive())
        return;

    const float lightChance = teleport->mLightChance;
    const float darkChance = teleport->mDarkChance;
    if (lightChance > 0.0f || darkChance > 0.0f) {
        Level &level = owner.getLevelFor(mob);
        const Vector3f position = mob.getPosition();
        const Vector3i block((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                             (int32_t) std::floor(position.z));
        const bool bright = brightnessAt(level, block) > DAYLIGHT_BRIGHTNESS;
        const bool underSky = block.y >= level.getHeightAt(block.x, block.z);
        // bright but under a roof: neither chance
        if (!bright || underSky) {
            const float chance = bright ? lightChance : darkChance;
            if (chance > 0.0f && chance > nextFloat()) {
                randomTeleport(owner, mob);
                return;
            }
        }
    }

    if (Actor *target = mob.getTarget(owner)) {
        const Vector3f from = mob.getPosition();
        const Vector3f to = target->getPosition();
        const float dx = to.x - from.x;
        const float dy = to.y - from.y;
        const float dz = to.z - from.z;
        if (dx * dx + dy * dy + dz * dz > teleport->mTargetDistanceSquared && teleport->mTargetChance > nextFloat())
            _teleportTowards(owner, mob, *teleport, Vector3f(to.x, to.y + eyeHeightOf(*target), to.z));
        return;
    }

    if (!teleport->mRandomTeleports)
        return;

    const auto entity = mob.getLevelEntity();
    if (!entity && !mob.mDetachedTeleport)
        mob.mDetachedTeleport.emplace();
    auto &state = entity ? entity.get_or_emplace<MobTeleportStateComponent>() : *mob.mDetachedTeleport;
    if (state.mCountdown > 1) {
        --state.mCountdown;
        return;
    }

    const int32_t minimum = teleport->mMinimumTicks;
    const int32_t maximum = teleport->mMaximumTicks;
    state.mCountdown = minimum;
    if (maximum > minimum)
        state.mCountdown += std::uniform_int_distribution<int32_t>(0, maximum - minimum - 1)(teleportRandom());
    randomTeleport(owner, mob);
}

bool MobTeleport::dodge(ServerNetworkHandler &owner, MobActor &mob, const ServerActor &projectile) {
    const auto *teleport = mob._fields<EntityDefinitions::Teleport>(EntityDefinitions::ComponentId::Teleport);
    if (teleport == nullptr || !teleport->mDodgeProjectiles || !dodges(owner, mob, *teleport, projectile))
        return false;

    for (int32_t attempt = 0; attempt < DODGE_ATTEMPTS; ++attempt) {
        if (teleportTo(owner, mob, *teleport, randomSpot(mob, teleport->mRandomCube)))
            return true;
    }
    return false;
}

bool MobTeleport::randomTeleport(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *teleport = mob._fields<EntityDefinitions::Teleport>(EntityDefinitions::ComponentId::Teleport);
    return teleport != nullptr && teleportTo(owner, mob, *teleport, randomSpot(mob, teleport->mRandomCube));
}

// the eye of the target, seen from the middle of the mob; the height offset is whole blocks, its top one left out
bool MobTeleport::_teleportTowards(ServerNetworkHandler &owner, MobActor &mob,
                                   const EntityDefinitions::Teleport &teleport, const Vector3f &target) {
    const Vector3f position = mob.getPosition();
    float dx = position.x - target.x;
    float dy = position.y + mob.getSize().mHeight * 0.5f - target.y;
    float dz = position.z - target.z;
    const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (length >= 0.0001f) {
        dx /= length;
        dy /= length;
        dz /= length;
    } else {
        dx = dy = dz = 0.0f;
    }

    const float minimum = teleport.mTargetMinimumDistance;
    const float distance = (teleport.mTargetMaximumDistance - minimum) * nextFloat() + minimum;
    const Vector3f &offset = teleport.mTargetOffset;
    const float x = position.x + (nextFloat() * 2.0f - 1.0f) * offset.x - dx * distance;
    const int32_t highest = (int32_t) offset.y;
    int32_t height = (int32_t) -offset.y;
    if (highest > height)
        height += std::uniform_int_distribution<int32_t>(0, highest - height - 1)(teleportRandom());
    const float y = position.y + (float) height - dy * distance;
    const float z = position.z + (nextFloat() * 2.0f - 1.0f) * offset.z - dz * distance;
    return teleportTo(owner, mob, teleport, Vector3f(x, y, z));
}
