#include "World/Actor/AI/Goal/LayEggGoal.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathFinder.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/FrogSpawnBlock.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace {
    void setLaying(ServerNetworkHandler &owner, MobActor &mob, bool laying) {
        if (mob.getFlags().get(ActorFlag::LayingEgg) == laying)
            return;
        mob.getFlags().set(ActorFlag::LayingEgg, laying);
        owner.syncActorFlags(mob);
    }
}

LayEggGoal::LayEggGoal(Settings movement, std::string egg, std::vector<std::string> supports, int32_t layTicks,
                      std::string sound, std::shared_ptr<json::Value> onLay, bool animate, bool laysFromBelow)
        : BaseMoveToBlockGoal(movement), mEgg(std::move(egg)), mSupports(std::move(supports)), mLayTicks(layTicks),
          mSound(std::move(sound)), mOnLay(std::move(onLay)), mAnimate(animate), mLaysFromBelow(laysFromBelow) {}

bool LayEggGoal::isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) {
    Level &level = owner.getLevelFor(mob);
    if (position.y >= level.getMaxY())
        return false;
    const auto *above = level.peekBlockPtr(position.x, position.y + 1, position.z);
    if (above == nullptr || above->mName != BlockNames::AIR)
        return false;
    if (FrogSpawnBlock::matches(mEgg))
        return FrogSpawnBlock::canRestAt(level, Vector3i(position.x, position.y + 1, position.z));

    const auto *support = level.peekBlockPtr(position.x, position.y, position.z);
    return support != nullptr && std::find(mSupports.begin(), mSupports.end(), support->mName) != mSupports.end();
}

bool LayEggGoal::canReach(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) const {
    const Vector3f above((float) position.x, (float) position.y + 1.0f, (float) position.z);
    Path path;
    if (!PathFinder::get().findPath(owner.getLevelFor(mob), mob, above, mob.getNavigation().getOptions(), path)
        || path.isEmpty())
        return false;
    if (path.reachesTarget())
        return true;

    const Vector3f &last = path.last();
    return mLaysFromBelow
           && Vector3i((int32_t) std::floor(last.x), (int32_t) std::floor(last.y), (int32_t) std::floor(last.z))
                      == position;
}

bool LayEggGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return !mFinished && BaseMoveToBlockGoal::canContinueToUse(owner, mob);
}

void LayEggGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mFinished = false;
    mElapsedTicks = 0;
    BaseMoveToBlockGoal::start(owner, mob);
}

void LayEggGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    BaseMoveToBlockGoal::stop(owner, mob);
    if (mAnimate)
        setLaying(owner, mob, false);
}

void LayEggGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    BaseMoveToBlockGoal::tick(owner, mob);
    if (!isReached()) {
        mElapsedTicks = 0;
        if (mAnimate)
            setLaying(owner, mob, false);
        return;
    }
    mob.getNavigation().stop(mob);
    if (mAnimate)
        setLaying(owner, mob, true);
    if (++mElapsedTicks < mLayTicks)
        return;

    mFinished = true;
    if (mAnimate)
        setLaying(owner, mob, false);
    const Vector3i &support = getTarget();
    const Vector3i position(support.x, support.y + 1, support.z);
    Level &level = owner.getLevelFor(mob);
    if (!isValidTarget(owner, mob, support))
        return;

    BlockState egg(mEgg);
    if (mEgg == BlockNames::TURTLE_EGG) {
        static constexpr std::array counts{"one_egg", "two_egg", "three_egg", "four_egg"};
        egg.mStates.putString("turtle_egg_count", counts[RandomTickSystem::nextInt((int32_t) counts.size())]);
    }
    if (!BlockChangeSystem::change(level, position, egg, BlockChangeCause::Form, true))
        return;
    if (FrogSpawnBlock::matches(mEgg))
        FrogSpawnBlock::scheduleHatch(level, position);
    if (!mSound.empty())
        owner.playLevelSound(level, mSound, VectorMath::centerOf(position));
    mob.setPregnant(owner, false);
    EntityEvents::fireTrigger(owner, mob, mOnLay.get());
}
