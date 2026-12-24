#include "World/Actor/AI/Goal/RaidGardenGoal.h"

#include "Core/Math/VectorMath.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/Component/MobShareables.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Level.h"

#include <algorithm>

namespace {
    bool hasGlowBerries(const BlockState &state) {
        return state.mName == BlockNames::CAVE_VINES_HEAD_WITH_BERRIES
               || state.mName == BlockNames::CAVE_VINES_BODY_WITH_BERRIES;
    }
}

RaidGardenGoal::RaidGardenGoal(Settings movement, std::vector<std::string> blocks, Timing timing)
        : BaseMoveToBlockGoal(movement), mBlocks(std::move(blocks)), mTiming(timing) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool RaidGardenGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return owner.getCurrentTick() >= mNextRaid && owner.getLevelFor(mob).getGameRules().getBool("mobgriefing")
           && BaseMoveToBlockGoal::canUse(owner, mob);
}

bool RaidGardenGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return !mFinished && BaseMoveToBlockGoal::canContinueToUse(owner, mob);
}

bool RaidGardenGoal::isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) {
    Level &level = owner.getLevelFor(mob);
    const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z);
    if (state == nullptr || !level.getGameRules().getBool("mobgriefing")
        || std::find(mBlocks.begin(), mBlocks.end(), state->mName) == mBlocks.end())
        return false;
    return hasGlowBerries(*state)
           || (state->mName == BlockNames::SWEET_BERRY_BUSH && state->mStates.getInt("growth", 0) >= 2);
}

void RaidGardenGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    BaseMoveToBlockGoal::start(owner, mob);
    mTicksAtTarget = 0;
    mFinished = false;
}

void RaidGardenGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    BaseMoveToBlockGoal::tick(owner, mob);
    const Vector3i &position = getTarget();
    mob.getLookControl().setLookAt(
            Vector3f((float) position.x + 0.5f, (float) position.y + 1.0f, (float) position.z + 0.5f));
    if (!isReached()) {
        mTicksAtTarget = 0;
        return;
    }
    const Vector3f hit = VectorMath::centerOf(position);
    mob.getNavigation().stop(mob);
    if (++mTicksAtTarget < mTiming.mInitialDelay || !isValidTarget(owner, mob, position))
        return;

    Level &level = owner.getLevelFor(mob);
    BlockState crop = *level.peekBlockPtr(position.x, position.y, position.z);
    const bool vine = hasGlowBerries(crop);
    const int32_t berries = vine ? 1 : crop.mStates.getInt("growth", 0) - 1 + MobActor::randomRange(0, 1);
    if (vine)
        crop = BlockState(BlockNames::CAVE_VINES, crop.mStates);
    else
        crop.mStates.putInt("growth", 1);

    mFinished = true;
    mNextRaid = owner.getCurrentTick() + mTiming.mEatDelay;
    if (!BlockChangeSystem::change(level, position, crop, BlockChangeCause::Fade, true))
        return;
    ItemStack drops = owner.createItemStack(vine ? "minecraft:glow_berries" : "minecraft:sweet_berries", berries);
    ItemStack picked = drops;
    picked.mCount = 1;
    if (MobShareables::wants(owner, mob, picked) && MobShareables::take(owner, mob, picked))
        --drops.mCount;
    if (drops.mCount > 0)
        owner.dropItem(level, hit, drops, ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);

    ++mCropsEaten;
    if (mTiming.mMaxToEat > 0 && mCropsEaten >= mTiming.mMaxToEat) {
        mCropsEaten = 0;
        mNextRaid = owner.getCurrentTick() + mTiming.mFullDelay;
    }
}
