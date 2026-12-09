#include "World/Actor/AI/Navigation/PathFinder.h"

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace {
    const int32_t DIRECT_MOVE_COST = NodeEvaluator::BLOCK_COST;
    const int32_t OBLIQUE_MOVE_COST = 14;
    const int32_t MAX_SMOOTH_LOOKAHEAD = 8;
    const float BLOCK_CENTER = 0.5f;

    const int32_t ORTHOGONAL_X[] = {1, 0, -1, 0};
    const int32_t ORTHOGONAL_Z[] = {0, 1, 0, -1};

    int64_t packPosition(int32_t x, int32_t y, int32_t z) {
        return ((int64_t) (x & 0x3FFFFFF) << 38) | ((int64_t) (z & 0x3FFFFFF) << 12) | (int64_t) (y & 0xFFF);
    }

    uint32_t hashPosition(int64_t key) {
        uint64_t value = (uint64_t) key * 0x9E3779B97F4A7C15ull;
        return (uint32_t) (value >> 32);
    }
}

PathFinder &PathFinder::get() {
    static PathFinder finder;
    return finder;
}

bool PathFinder::tryReserveSearch(int64_t tick) {
    static int64_t currentTick = -1;
    static int32_t searches = 0;

    if (tick != currentTick) {
        currentTick = tick;
        searches = 0;
    }

    if (searches >= MAX_SEARCHES_PER_TICK)
        return false;

    searches++;
    return true;
}

bool PathFinder::findPath(Level &level, const MobActor &mob, const Vector3f &target, const PathOptions &options,
                          Path &path) {
    return findPath(level, mob, mob.getSize(), target, options, path);
}

bool PathFinder::findPath(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                          const PathOptions &options, Path &path) {
    return findPath(level, actor, size, target, options, Limits(), path);
}

bool PathFinder::findPath(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                          const PathOptions &options, const Limits &limits, Path &path) {
    path.clear();
    mNodes.clear();
    mHeap.clear();
    if (mNodes.capacity() < INDEX_CAPACITY / 2) {
        mNodes.reserve(INDEX_CAPACITY / 2);
        mHeap.reserve(INDEX_CAPACITY / 2);
    }

    mStamp++;
    if (mStamp == 0) {
        mIndexStamps.fill(0);
        mStamp = 1;
    }

    const Vector3f position = actor.getPosition();
    const bool inWater = LiquidBlocksFetch::at(level, position).water;
    mEvaluator.prepare(level, actor, size.mWidth, size.mHeight, position, inWater, options);

    // a mob floating on lava paths from and to the lava surface: its paths end on top of the lava
    mTargetX = (int32_t) std::floor(target.x);
    mTargetZ = (int32_t) std::floor(target.z);
    mTargetY = mEvaluator.aboveLava(mTargetX, (int32_t) std::floor(target.y), mTargetZ);

    const int32_t startX = (int32_t) std::floor(position.x);
    const int32_t startZ = (int32_t) std::floor(position.z);
    mMaxDistanceSquared = -1;
    _offer(startX, mEvaluator.aboveLava(startX, (int32_t) std::floor(position.y), startZ), startZ, 0, -1);
    int32_t current = _heapPop();
    mNodes[current].mClosed = true;
    // the start stays whatever its distance: the game bounds only the nodes it reaches from there
    if (limits.mMaxDistance >= 0.0f)
        mMaxDistanceSquared = (int64_t) (limits.mMaxDistance * limits.mMaxDistance);

    int32_t budget = limits.mMaxExpansions;
    bool reached = false;
    while (true) {
        const Node &node = mNodes[current];
        if (node.mX == mTargetX && node.mY == mTargetY && node.mZ == mTargetZ) {
            reached = true;
            break;
        }

        _expand(current);
        if (mHeap.empty() || budget-- <= 0)
            break;

        current = _heapPop();
        mNodes[current].mClosed = true;
    }

    int32_t end = current;
    if (!reached) {
        int64_t nearestDistance = INT64_MAX;
        for (int32_t index = 0; index < (int32_t) mNodes.size(); ++index) {
            const Node &node = mNodes[index];
            if (!node.mClosed)
                continue;

            const int64_t distance = _distanceSquaredToTarget(node.mX, node.mY, node.mZ);
            if (distance < nearestDistance) {
                nearestDistance = distance;
                end = index;
            }
        }
    }

    _buildPath(end, reached, position, target, path);
    return !path.isEmpty();
}

bool PathFinder::findDirectPath(Level &level, const MobActor &mob, const Vector3f &target, const PathOptions &options,
                                Path &path) {
    if (!options.isVolumetric())
        return false;

    const Vector3f position = mob.getPosition();
    const ActorSize size = mob.getSize();
    mEvaluator.prepare(level, mob, size.mWidth, size.mHeight, position, LiquidBlocksFetch::at(level, position).water,
                       options);
    if (mEvaluator.hasBarrier(position, target))
        return false;

    path.clear();
    path.add(target);
    path.setReachesTarget(true);
    return true;
}

int32_t PathFinder::_findNode(int32_t x, int32_t y, int32_t z) const {
    const int64_t key = packPosition(x, y, z);
    uint32_t slot = hashPosition(key) & (INDEX_CAPACITY - 1);

    for (uint32_t probe = 0; probe < INDEX_CAPACITY; ++probe) {
        if (mIndexStamps[slot] != mStamp)
            return -1;
        if (mIndexKeys[slot] == key)
            return mIndexValues[slot];
        slot = (slot + 1) & (INDEX_CAPACITY - 1);
    }
    return -1;
}

void PathFinder::_offer(int32_t x, int32_t y, int32_t z, int32_t g, int32_t parent) {
    const int32_t existing = _findNode(x, y, z);
    if (existing >= 0) {
        Node &node = mNodes[existing];
        if (node.mClosed || g >= node.mG)
            return;

        node.mG = g;
        node.mParent = parent;
        _siftUp(node.mHeapIndex);
        return;
    }

    if (mMaxDistanceSquared >= 0 && _distanceSquaredToTarget(x, y, z) >= mMaxDistanceSquared)
        return;
    if (mNodes.size() >= INDEX_CAPACITY / 2)
        return;

    const int32_t index = (int32_t) mNodes.size();
    mNodes.push_back({x, y, z, g, _heuristic(x, y, z), parent, NOT_IN_HEAP, false});

    const int64_t key = packPosition(x, y, z);
    uint32_t slot = hashPosition(key) & (INDEX_CAPACITY - 1);
    while (mIndexStamps[slot] == mStamp)
        slot = (slot + 1) & (INDEX_CAPACITY - 1);

    mIndexStamps[slot] = mStamp;
    mIndexKeys[slot] = key;
    mIndexValues[slot] = index;

    _heapPush(index);
}

void PathFinder::_expand(int32_t nodeIndex) {
    const PathOptions &options = mEvaluator.getOptions();
    if (options.isVolumetric()) {
        _expandVolume(nodeIndex, options.mMode == NavigationMode::Swim);
        return;
    }

    _expandGround(nodeIndex);

    const Node &node = mNodes[nodeIndex];
    if (options.swimsThroughWater() && mEvaluator.isOpen(node.mX, node.mY, node.mZ, true))
        _expandVolume(nodeIndex, true);
}

void PathFinder::_expandGround(int32_t nodeIndex) {
    const Node node = mNodes[nodeIndex];

    const int32_t selfOffset = mEvaluator.availableOffset(node.mX, node.mY, node.mZ);
    if (selfOffset != NodeEvaluator::NO_OFFSET && selfOffset != 0)
        _offer(node.mX, node.mY + selfOffset, node.mZ, node.mG, nodeIndex);

    if (mEvaluator.getOptions().mMode == NavigationMode::Climb) {
        if (mEvaluator.canClimb(node.mX, node.mY + 1, node.mZ))
            _offer(node.mX, node.mY + 1, node.mZ, node.mG + DIRECT_MOVE_COST, nodeIndex);
        if (mEvaluator.canClimb(node.mX, node.mY - 1, node.mZ))
            _offer(node.mX, node.mY - 1, node.mZ, node.mG + DIRECT_MOVE_COST, nodeIndex);
    }

    bool open[4];
    for (int32_t direction = 0; direction < 4; ++direction) {
        const int32_t x = node.mX + ORTHOGONAL_X[direction];
        const int32_t z = node.mZ + ORTHOGONAL_Z[direction];
        const int32_t offset = mEvaluator.availableOffset(x, node.mY, z);
        open[direction] = offset != NodeEvaluator::NO_OFFSET;
        if (!open[direction])
            continue;

        const int32_t y = node.mY + offset;
        const int32_t jump = offset > 0 ? mEvaluator.jumpCost() : 0;
        _offer(x, y, z, node.mG + DIRECT_MOVE_COST + mEvaluator.extraCost(x, y, z) + jump, nodeIndex);
    }

    for (int32_t direction = 0; direction < 4; ++direction) {
        const int32_t next = (direction + 1) & 3;
        if (!open[direction] || !open[next])
            continue;

        const int32_t x = node.mX + ORTHOGONAL_X[direction] + ORTHOGONAL_X[next];
        const int32_t z = node.mZ + ORTHOGONAL_Z[direction] + ORTHOGONAL_Z[next];
        const int32_t offset = mEvaluator.availableOffset(x, node.mY, z);
        if (offset != 0 && (offset == NodeEvaluator::NO_OFFSET || !mEvaluator.isInWater()))
            continue;

        const int32_t y = node.mY + offset;
        _offer(x, y, z, node.mG + OBLIQUE_MOVE_COST + mEvaluator.extraCost(x, y, z), nodeIndex);
    }
}

// 18 face and edge neighbours, no corners; an edge move needs both face moves it cuts across open: no corner clipping
void PathFinder::_expandVolume(int32_t nodeIndex, bool swimming) {
    const Node node = mNodes[nodeIndex];

    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dz = -1; dz <= 1; ++dz) {
                const int32_t axes = (dx != 0) + (dy != 0) + (dz != 0);
                if (axes == 0 || axes == 3)
                    continue;

                const int32_t x = node.mX + dx;
                const int32_t y = node.mY + dy;
                const int32_t z = node.mZ + dz;
                if (!mEvaluator.isOpen(x, y, z, swimming))
                    continue;

                if (axes == 2
                    && ((dx != 0 && !mEvaluator.isOpen(node.mX + dx, node.mY, node.mZ, swimming))
                        || (dy != 0 && !mEvaluator.isOpen(node.mX, node.mY + dy, node.mZ, swimming))
                        || (dz != 0 && !mEvaluator.isOpen(node.mX, node.mY, node.mZ + dz, swimming))))
                    continue;

                const int32_t cost = axes == 1 ? DIRECT_MOVE_COST : OBLIQUE_MOVE_COST;
                _offer(x, y, z, node.mG + cost + mEvaluator.extraCost(x, y, z), nodeIndex);
            }
        }
    }
}

int32_t PathFinder::_heuristic(int32_t x, int32_t y, int32_t z) const {
    const int32_t dx = std::abs(mTargetX - x);
    const int32_t dz = std::abs(mTargetZ - z);
    const int32_t diagonal = std::min(dx, dz);
    const int32_t straight = std::max(dx, dz) - diagonal;
    return diagonal * OBLIQUE_MOVE_COST + straight * DIRECT_MOVE_COST + std::abs(mTargetY - y) * DIRECT_MOVE_COST;
}

int64_t PathFinder::_distanceSquaredToTarget(int32_t x, int32_t y, int32_t z) const {
    const int64_t dx = x - mTargetX;
    const int64_t dy = y - mTargetY;
    const int64_t dz = z - mTargetZ;
    return dx * dx + dy * dy + dz * dz;
}

void PathFinder::_heapPush(int32_t nodeIndex) {
    mNodes[nodeIndex].mHeapIndex = (int32_t) mHeap.size();
    mHeap.push_back(nodeIndex);
    _siftUp(mNodes[nodeIndex].mHeapIndex);
}

int32_t PathFinder::_heapPop() {
    const int32_t top = mHeap.front();
    const int32_t last = mHeap.back();
    mHeap.pop_back();
    mNodes[top].mHeapIndex = NOT_IN_HEAP;

    if (!mHeap.empty()) {
        mHeap[0] = last;
        mNodes[last].mHeapIndex = 0;
        _siftDown(0);
    }
    return top;
}

void PathFinder::_siftUp(int32_t heapIndex) {
    while (heapIndex > 0) {
        const int32_t parent = (heapIndex - 1) / 2;
        if (!_less(mHeap[heapIndex], mHeap[parent]))
            return;

        std::swap(mHeap[heapIndex], mHeap[parent]);
        mNodes[mHeap[heapIndex]].mHeapIndex = heapIndex;
        mNodes[mHeap[parent]].mHeapIndex = parent;
        heapIndex = parent;
    }
}

void PathFinder::_siftDown(int32_t heapIndex) {
    const int32_t size = (int32_t) mHeap.size();
    while (true) {
        const int32_t left = heapIndex * 2 + 1;
        const int32_t right = left + 1;
        int32_t smallest = heapIndex;

        if (left < size && _less(mHeap[left], mHeap[smallest]))
            smallest = left;
        if (right < size && _less(mHeap[right], mHeap[smallest]))
            smallest = right;
        if (smallest == heapIndex)
            return;

        std::swap(mHeap[heapIndex], mHeap[smallest]);
        mNodes[mHeap[heapIndex]].mHeapIndex = heapIndex;
        mNodes[mHeap[smallest]].mHeapIndex = smallest;
        heapIndex = smallest;
    }
}

bool PathFinder::_less(int32_t left, int32_t right) const {
    const Node &a = mNodes[left];
    const Node &b = mNodes[right];
    const int32_t fa = a.mG + a.mH;
    const int32_t fb = b.mG + b.mH;
    return fa != fb ? fa < fb : a.mH < b.mH;
}

void PathFinder::_buildPath(int32_t endIndex, bool reachesTarget, const Vector3f &start, const Vector3f &target,
                            Path &path) {
    mChain.clear();
    for (int32_t index = endIndex; index > 0; index = mNodes[index].mParent) {
        const Node &node = mNodes[index];
        mChain.emplace_back((float) node.mX + BLOCK_CENTER, (float) node.mY, (float) node.mZ + BLOCK_CENTER);
    }
    std::reverse(mChain.begin(), mChain.end());

    // a walking path ends on the middle of its last block, as the game's does: the target itself can sit on a block
    // edge, where the mob stops and slides off
    const Vector3f &last = mChain.empty() ? start : mChain.back();
    if (reachesTarget && mEvaluator.getOptions().isVolumetric() && !mEvaluator.hasBarrier(last, target))
        mChain.push_back(target);
    // already on the target's block: the path is that block alone
    if (mChain.empty() && reachesTarget && !mNodes.empty())
        mChain.emplace_back((float) mNodes[0].mX + BLOCK_CENTER, (float) mNodes[0].mY,
                            (float) mNodes[0].mZ + BLOCK_CENTER);

    Vector3f anchor = start;
    const int32_t count = (int32_t) mChain.size();
    int32_t index = 0;
    while (index < count) {
        int32_t furthest = index;
        const int32_t limit = std::min(count - 1, index + MAX_SMOOTH_LOOKAHEAD);
        while (furthest < limit && !mEvaluator.hasBarrier(anchor, mChain[furthest + 1]))
            furthest++;

        path.add(mChain[furthest]);
        anchor = mChain[furthest];
        index = furthest + 1;
    }

    path.setReachesTarget(reachesTarget);
}
