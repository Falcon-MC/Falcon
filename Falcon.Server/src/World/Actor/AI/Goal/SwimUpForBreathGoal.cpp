#include "World/Actor/AI/Goal/SwimUpForBreathGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>

namespace {
    constexpr int32_t MIN_REQUIRED_AIR = 150;
    constexpr int32_t AIR_PER_ASCENT_BLOCK = 5;
    constexpr int32_t REPATH_TICKS = 10;
}

SwimUpForBreathGoal::SwimUpForBreathGoal(float speed, int32_t searchRadius, int32_t searchHeight,
                                       LiquidMaterial material)
        : mSpeed(speed), mSearchRadius(searchRadius), mSearchHeight(searchHeight), mMaterial(material) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

bool SwimUpForBreathGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.getComponent("minecraft:breathable") == nullptr)
        return false;

    Level &level = owner.getLevelFor(mob);
    const auto &position = mob.getPosition();
    const int32_t air = mob.getAirSupply();
    const int32_t baseY = (int32_t) std::floor(position.y);
    const int32_t maxRise = level.getMaxY() - baseY;
    if (air >= std::max(MIN_REQUIRED_AIR, maxRise * AIR_PER_ASCENT_BLOCK))
        return false;
    mRequiredAir = MIN_REQUIRED_AIR;
    if (air < mRequiredAir && maxRise < MIN_REQUIRED_AIR / AIR_PER_ASCENT_BLOCK)
        return true;

    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t z = (int32_t) std::floor(position.z);
    for (int32_t rise = 0; rise <= maxRise; ++rise) {
        for (int32_t dx = -mSearchRadius; dx <= mSearchRadius; ++dx) {
            for (int32_t dz = -mSearchRadius; dz <= mSearchRadius; ++dz) {
                if (!_isAirAboveMaterial(level, Vector3i(x + dx, baseY + rise, z + dz)))
                    continue;
                mRequiredAir = std::max(MIN_REQUIRED_AIR, rise * AIR_PER_ASCENT_BLOCK);
                return air < mRequiredAir;
            }
        }
    }
    return air < mRequiredAir;
}

bool SwimUpForBreathGoal::canContinueToUse(ServerNetworkHandler &, MobActor &mob) {
    return mob.getAirSupply() < mRequiredAir;
}

bool SwimUpForBreathGoal::_isAirAboveMaterial(Level &level, const Vector3i &position) const {
    const auto *state = level.peekBlockPtr(position.x, position.y, position.z);
    if (state == nullptr || state->mName != BlockNames::AIR)
        return false;
    if (mMaterial == LiquidMaterial::None)
        return true;
    const auto liquid = level.getLiquidInfo(position.x, position.y - 1, position.z);
    return mMaterial == LiquidMaterial::Water ? liquid.water : liquid.lava;
}

void SwimUpForBreathGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    _findSurface(owner, mob);
    mTicksUntilRepath = REPATH_TICKS;
}

void SwimUpForBreathGoal::stop(ServerNetworkHandler &, MobActor &mob) {
    mob.getNavigation().stop(mob);
}

void SwimUpForBreathGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (--mTicksUntilRepath > 0)
        return;
    _findSurface(owner, mob);
    mTicksUntilRepath = REPATH_TICKS;
}

void SwimUpForBreathGoal::_findSurface(ServerNetworkHandler &owner, MobActor &mob) const {
    Level &level = owner.getLevelFor(mob);
    const auto &position = mob.getPosition();
    const int32_t baseX = (int32_t) std::floor(position.x);
    const int32_t baseY = (int32_t) std::floor(position.y);
    const int32_t baseZ = (int32_t) std::floor(position.z);
    const int32_t top = std::min(baseY + mSearchHeight, level.getMaxY());
    Vector3f target(position.x, (float) top, position.z);
    for (int32_t y = baseY; y <= top; ++y) {
        bool found = false;
        for (int32_t dx = -mSearchRadius; dx <= mSearchRadius; ++dx) {
            for (int32_t dz = -mSearchRadius; dz <= mSearchRadius; ++dz) {
                const Vector3i cell(baseX + dx, y, baseZ + dz);
                if (!_isAirAboveMaterial(level, cell))
                    continue;
                found = true;
                if (std::abs(dx) + std::abs(dz) <= mSearchRadius)
                    target = Vector3f((float) cell.x + 0.5f, (float) cell.y, (float) cell.z + 0.5f);
            }
        }
        if (found)
            break;
    }

    mob.getNavigation().moveTo(target, mSpeed);
}
