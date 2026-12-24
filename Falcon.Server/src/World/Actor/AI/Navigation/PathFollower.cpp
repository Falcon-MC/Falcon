#include "World/Actor/AI/Navigation/PathFollower.h"

#include "World/Actor/AI/Navigation/FlyFollower.h"
#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/SwimFollower.h"
#include "World/Actor/AI/Navigation/WalkFollower.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "Network/ServerNetworkHandler.h"

#include <cmath>

bool PathFollower::Step::isInWater() {
    if (!mLiquids.has_value())
        mLiquids = MobTravelSystem::liquidAround(mLevel, mMob);
    return mLiquids->water;
}

bool PathFollower::Step::isInLiquid() {
    return isInWater() || mLiquids->lava;
}

const PathFollower &PathFollower::of(const MobActor &mob) {
    struct Kind {
        const char *mComponent;
        const PathFollower *mFollower;
    };

    static const WalkFollower walk{};
    static const GenericFollower generic{};
    static const FloatFollower floating{};
    static const ClimbFollower climb{};
    static const SwimFollower swim{};
    static const FlyFollower fly{};
    static const HoverFollower hover{};
    // the game's order: a mob keeps the first one it has
    static const Kind kinds[] = {{"minecraft:navigation.walk", &walk}, {"minecraft:navigation.generic", &generic},
                                 {"minecraft:navigation.float", &floating}, {"minecraft:navigation.climb", &climb},
                                 {"minecraft:navigation.swim", &swim}, {"minecraft:navigation.fly", &fly},
                                 {"minecraft:navigation.hover", &hover}};
    for (const Kind &kind: kinds) {
        if (mob.getComponent(kind.mComponent) != nullptr)
            return *kind.mFollower;
    }
    return walk;
}

size_t PathFollower::_endOfHeight(const Path &path, float y) {
    const float height = std::floor(y);
    size_t end = path.getIndex();
    while (end < path.size() && std::floor(path.at(end).y) == height)
        ++end;
    return end;
}

void PathFollower::_setFlag(Step &step, ActorFlag flag, bool value) {
    ActorFlags &flags = step.mMob.getFlags();
    if (flags.get(flag) == value)
        return;

    flags.set(flag, value);
    step.mOwner.syncActorFlags(step.mMob);
}
