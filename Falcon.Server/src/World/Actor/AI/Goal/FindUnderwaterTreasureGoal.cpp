#include "World/Actor/AI/Goal/FindUnderwaterTreasureGoal.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/ChunkGenerator.h"
#include "World/Level/LevelGen/Structure/StructureFeature.h"

#include <algorithm>
#include <cmath>

namespace {
    constexpr int32_t STRUCTURE_RADIUS_IN_CHUNKS = 32;
    constexpr int32_t REPATH_TICKS = 10;
    constexpr int32_t MAX_PATH_MISSES = 4;
    constexpr float REACHED_DISTANCE_SQUARED = 4.0f;

    bool isTreasureTable(const std::string &table) {
        return table.starts_with("loot_tables/chests/shipwreck")
               || table.starts_with("loot_tables/chests/underwater_ruin_");
    }
}

FindUnderwaterTreasureGoal::FindUnderwaterTreasureGoal(float speed, int32_t searchRange, float stopDistance)
        : mSpeed(speed), mSearchRange(std::clamp(searchRange, 0, 64)),
          mStopDistanceSquared(stopDistance * stopDistance) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool FindUnderwaterTreasureGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return mob.getFlags().get(ActorFlag::Bribed) && !mob.isRiding()
           && LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition()).water;
}

void FindUnderwaterTreasureGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    if (mOrigin.has_value())
        return;

    Level &level = owner.getLevelFor(mob);
    mOrigin = mob.getPosition();
    mDestination = _findChest(level, *mOrigin);
    mFoundChest = mDestination.has_value();
    if (!mFoundChest && level.getDimensionType() == DimensionType::Overworld)
        _findCandidates(level);
}

void FindUnderwaterTreasureGoal::stop(ServerNetworkHandler &, MobActor &mob) {
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
}

void FindUnderwaterTreasureGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    Level &level = owner.getLevelFor(mob);
    const Vector3f &position = mob.getPosition();
    if (!mOrigin.has_value() || VectorMath::distanceSquared(position, *mOrigin) >= mStopDistanceSquared) {
        _finish(owner, mob);
        return;
    }

    if (!mDestination.has_value()) {
        if (mCandidates.empty()) {
            _finish(owner, mob);
            return;
        }
        const Candidate candidate = mCandidates.back();
        mCandidates.pop_back();
        const ChunkGenerator &generator = level.getGenerator();
        if (candidate.mFeature->isStartChunk(generator, candidate.mChunkX, candidate.mChunkZ)) {
            const float x = (float) (candidate.mChunkX * 16 + candidate.mFeature->getBlockOffset());
            const float z = (float) (candidate.mChunkZ * 16 + candidate.mFeature->getBlockOffset());
            mDestination = Vector3f(x, position.y, z);
            mCandidates.clear();
        }
        return;
    }

    if (--mTicksUntilRepath > 0)
        return;
    mTicksUntilRepath = REPATH_TICKS;
    if (!mFoundChest) {
        if (const auto chest = _findChest(level, position)) {
            mDestination = chest;
            mFoundChest = true;
        }
    }
    if (VectorMath::distanceSquared(position, *mDestination) <= REACHED_DISTANCE_SQUARED) {
        _finish(owner, mob);
        return;
    }

    const auto target = _swimTarget(level, position);
    const bool madeProgress = !mPreviousPosition.has_value()
                              || VectorMath::distanceSquared(position, *mPreviousPosition) > 0.0625f;
    mPreviousPosition = position;
    if (target.has_value() && madeProgress)
        mMisses = 0;
    else if (++mMisses >= MAX_PATH_MISSES) {
        _finish(owner, mob);
        return;
    }
    if (target.has_value()) {
        mob.getNavigation().moveTo(*target, mSpeed);
        mob.getLookControl().setLookAt(*target);
    }
}

std::optional<Vector3f> FindUnderwaterTreasureGoal::_findChest(Level &level, const Vector3f &position) const {
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t z = (int32_t) std::floor(position.z);
    float bestDistance = (float) (mSearchRange * mSearchRange);
    std::optional<Vector3f> best;
    for (int32_t chunkX = (x - mSearchRange) >> 4; chunkX <= ((x + mSearchRange) >> 4); ++chunkX) {
        for (int32_t chunkZ = (z - mSearchRange) >> 4; chunkZ <= ((z + mSearchRange) >> 4); ++chunkZ) {
            level.getBlockActors().forEachInChunk(chunkX, chunkZ, [&](BlockActor &actor) {
                if (dynamic_cast<ChestBlockActor *>(&actor) == nullptr || !isTreasureTable(actor.getLootTable()))
                    return;
                const Vector3f location = VectorMath::centerOf(actor.getPosition());
                const float distance = VectorMath::distanceSquared(position, location);
                if (distance <= bestDistance) {
                    best = location;
                    bestDistance = distance;
                }
            });
        }
    }
    return best;
}

void FindUnderwaterTreasureGoal::_findCandidates(Level &level) {
    const Vector3f &position = *mOrigin;
    const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
    const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
    const int32_t radius = STRUCTURE_RADIUS_IN_CHUNKS;
    for (const char *name: {"shipwreck", "ocean_ruin"}) {
        const StructureFeature *feature = StructureFeature::get(name);
        if (feature == nullptr)
            continue;
        const auto candidates = feature->getCandidatesIn(level.getSeed(), chunkX - radius, chunkZ - radius,
                                                         chunkX + radius, chunkZ + radius);
        for (const StructureChunkPos &candidate: candidates) {
            const float dx = (float) (candidate.x * 16 + feature->getBlockOffset()) - position.x;
            const float dz = (float) (candidate.z * 16 + feature->getBlockOffset()) - position.z;
            mCandidates.push_back({feature, candidate.x, candidate.z, dx * dx + dz * dz});
        }
    }
    std::sort(mCandidates.begin(), mCandidates.end(), [](const Candidate &a, const Candidate &b) {
        return a.mDistanceSquared > b.mDistanceSquared;
    });
}

void FindUnderwaterTreasureGoal::_finish(ServerNetworkHandler &owner, MobActor &mob) {
    mob.getFlags().set(ActorFlag::Bribed, false);
    owner.syncActorFlags(mob);
    mob.getNavigation().stop(mob);
    mOrigin.reset();
    mDestination.reset();
    mPreviousPosition.reset();
    mCandidates.clear();
    mTicksUntilRepath = 0;
    mMisses = 0;
}

std::optional<Vector3f> FindUnderwaterTreasureGoal::_swimTarget(Level &level, const Vector3f &position) const {
    const float dx = mDestination->x - position.x;
    const float dy = mDestination->y - position.y;
    const float dz = mDestination->z - position.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    for (float step: {8.0f, 4.0f, 2.0f}) {
        const float fraction = std::min(step / distance, 1.0f);
        const Vector3f candidate(position.x + dx * fraction, position.y + dy * fraction, position.z + dz * fraction);
        for (float yOffset: {0.0f, 1.0f, -1.0f, 2.0f, -2.0f}) {
            const Vector3f waypoint(candidate.x, candidate.y + yOffset, candidate.z);
            if (LiquidBlocksFetch::at(level, waypoint).water)
                return waypoint;
        }
    }
    return std::nullopt;
}
