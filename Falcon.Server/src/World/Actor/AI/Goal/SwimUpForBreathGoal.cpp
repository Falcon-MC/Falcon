#include "World/Actor/AI/Goal/SwimUpForBreathGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
    constexpr int32_t LOW_AIR_TICKS = 40;
    constexpr int32_t REPATH_TICKS = 10;
}

SwimUpForBreathGoal::SwimUpForBreathGoal(float speed, int32_t searchRadius, int32_t searchHeight,
                                       LiquidMaterial material)
        : mSpeed(speed), mSearchRadius(searchRadius), mSearchHeight(searchHeight), mMaterial(material) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

bool SwimUpForBreathGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return mob.getAirSupply() <= LOW_AIR_TICKS && canContinueToUse(owner, mob);
}

bool SwimUpForBreathGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.getComponent("minecraft:breathable") == nullptr || mob.getAirSupply() >= mob.getMaxAirSupply())
        return false;
    const auto &position = mob.getPosition();
    const LiquidInfo liquid = owner.getLevelFor(mob).getLiquidInfo(
            (int32_t) std::floor(position.x), (int32_t) std::floor(position.y + mob.getSize().mHeight),
            (int32_t) std::floor(position.z));
    return (liquid.water && mMaterial != LiquidMaterial::Lava) || (liquid.lava && mMaterial != LiquidMaterial::Water);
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
    int32_t nearest = std::numeric_limits<int32_t>::max();

    for (int32_t y = baseY + 1; y <= top; ++y) {
        const int32_t rise = y - baseY;
        if (rise * rise >= nearest)
            break;
        for (int32_t dx = -mSearchRadius; dx <= mSearchRadius; ++dx) {
            for (int32_t dz = -mSearchRadius; dz <= mSearchRadius; ++dz) {
                const int32_t distance = rise * rise + dx * dx + dz * dz;
                if (distance >= nearest || dx * dx + dz * dz > mSearchRadius * mSearchRadius)
                    continue;
                const int32_t x = baseX + dx;
                const int32_t z = baseZ + dz;
                const auto *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr || state->mName != BlockNames::AIR)
                    continue;
                const LiquidInfo below = level.getLiquidInfo(x, y - 1, z);
                if ((below.water && mMaterial != LiquidMaterial::Lava)
                    || (below.lava && mMaterial != LiquidMaterial::Water)) {
                    nearest = distance;
                    target = Vector3f((float) x + 0.5f, (float) y, (float) z + 0.5f);
                }
            }
        }
    }

    mob.getNavigation().moveTo(target, mSpeed);
}
