#include "World/Actor/AI/Navigation/PathFinder.h"

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {
    const int32_t MAX_SMOOTH_LOOKAHEAD = 8;
    const float BLOCK_CENTER = 0.5f;
    // the game weighs its straight-line estimate: the search heads for the target before it widens
    const float HEURISTIC_WEIGHT = 1.5f;

    const int32_t ORTHOGONAL_X[] = {1, 0, -1, 0};
    const int32_t ORTHOGONAL_Z[] = {0, 1, 0, -1};

    int64_t packPosition(int32_t x, int32_t y, int32_t z) {
        return ((int64_t) (x & 0x3FFFFFF) << 38) | ((int64_t) (z & 0x3FFFFFF) << 12) | (int64_t) (y & 0xFFF);
    }

    uint32_t hashPosition(int64_t key) {
        uint64_t value = (uint64_t) key * 0x9E3779B97F4A7C15ull;
        return (uint32_t) (value >> 32);
    }

    // the evaluator counts in tenths of a block
    float blocksOf(int32_t cost) {
        return (float) cost / (float) NodeEvaluator::BLOCK_COST;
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
    Limits limits;
    limits.mMaxDistance = mob.getFollowRange();
    return findPath(level, mob, mob.getSize(), target, options, limits, path);
}

bool PathFinder::findPath(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                          const PathOptions &options, const Limits &limits, Path &path) {
    path.clear();
    mNodes.clear();
    mHeap.clear();
    if (mNodes.capacity() < MAX_NODES) {
        mNodes.reserve(MAX_NODES);
        mHeap.reserve(MAX_NODES);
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
    _offer(startX, mEvaluator.aboveLava(startX, (int32_t) std::floor(position.y), startZ), startZ, 0.0f, 0.0f, -1);
    int32_t current = _heapPop();
    mNodes[current].mClosed = true;
    // the start stays whatever its distance: the game bounds only the nodes it reaches from there
    if (limits.mMaxDistance >= 0.0f)
        mMaxDistanceSquared = (int64_t) (limits.mMaxDistance * limits.mMaxDistance);

    int32_t budget = limits.mMaxExpansions;
    // a partial path ends on the popped node nearest the target, the first of equals
    int32_t nearest = current;
    bool reached = false;
    while (true) {
        const Node &node = mNodes[current];
        if (node.mX == mTargetX && node.mY == mTargetY && node.mZ == mTargetZ) {
            reached = true;
            break;
        }
        if (node.mH < mNodes[nearest].mH)
            nearest = current;

        _expand(current);
        if (mHeap.empty() || budget-- <= 0)
            break;

        current = _heapPop();
        mNodes[current].mClosed = true;
    }

    _buildPath(reached ? current : nearest, reached, position, target, path);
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

void PathFinder::_offer(int32_t x, int32_t y, int32_t z, float extra, float jump, int32_t parent) {
    // a move costs its straight-line length, a drop or a climb included
    float step = 0.0f;
    float base = 0.0f;
    if (parent >= 0) {
        const Node &from = mNodes[parent];
        const int32_t dx = x - from.mX;
        const int32_t dy = y - from.mY;
        const int32_t dz = z - from.mZ;
        const int32_t squared = dx * dx + dy * dy + dz * dz;
        step = squared == 1 ? 1.0f : std::sqrt((float) squared);
        base = from.mG;
    }

    const int32_t existing = _findNode(x, y, z);
    if (existing >= 0) {
        Node &node = mNodes[existing];
        if (node.mClosed)
            return;

        const float g = base + step + node.mExtra + jump;
        if (g >= node.mG)
            return;

        node.mG = g;
        node.mF = node.mExtra + node.mH + g;
        node.mParent = parent;
        _siftUp(node.mHeapIndex);
        return;
    }

    if (mMaxDistanceSquared >= 0 && _distanceSquaredToTarget(x, y, z) >= mMaxDistanceSquared)
        return;
    // only a budget above the game's gets here
    if (mNodes.size() >= MAX_NODES)
        return;

    const int32_t index = (int32_t) mNodes.size();
    const float g = parent >= 0 ? base + step + extra + jump : 0.0f;
    const float h = _heuristic(x, y, z);
    mNodes.push_back({x, y, z, g, h, extra + h + g, extra, parent, NOT_IN_HEAP, false});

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
        _offer(node.mX, node.mY + selfOffset, node.mZ, 0.0f, 0.0f, nodeIndex);

    if (mEvaluator.getOptions().mMode == NavigationMode::Climb) {
        if (mEvaluator.canClimb(node.mX, node.mY + 1, node.mZ))
            _offer(node.mX, node.mY + 1, node.mZ, 0.0f, 0.0f, nodeIndex);
        if (mEvaluator.canClimb(node.mX, node.mY - 1, node.mZ))
            _offer(node.mX, node.mY - 1, node.mZ, 0.0f, 0.0f, nodeIndex);
    }

    const float jump = blocksOf(mEvaluator.jumpCost());
    bool open[4];
    for (int32_t direction = 0; direction < 4; ++direction) {
        const int32_t x = node.mX + ORTHOGONAL_X[direction];
        const int32_t z = node.mZ + ORTHOGONAL_Z[direction];
        const int32_t offset = mEvaluator.availableOffset(x, node.mY, z);
        open[direction] = offset != NodeEvaluator::NO_OFFSET;
        if (!open[direction])
            continue;

        const int32_t y = node.mY + offset;
        _offer(x, y, z, blocksOf(mEvaluator.extraCost(x, y, z)), offset > 0 ? jump : 0.0f, nodeIndex);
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
        _offer(x, y, z, blocksOf(mEvaluator.extraCost(x, y, z)), 0.0f, nodeIndex);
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

                _offer(x, y, z, blocksOf(mEvaluator.extraCost(x, y, z)), 0.0f, nodeIndex);
            }
        }
    }
}

float PathFinder::_heuristic(int32_t x, int32_t y, int32_t z) const {
    const float dx = (float) (mTargetX - x);
    const float dy = (float) (mTargetY - y);
    const float dz = (float) (mTargetZ - z);
    return std::sqrt(dx * dx + dy * dy + dz * dz) * HEURISTIC_WEIGHT;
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

// the game's heap orders by f alone: a node never passes a parent of equal f
void PathFinder::_siftUp(int32_t heapIndex) {
    const int32_t moved = mHeap[heapIndex];
    const float f = mNodes[moved].mF;
    while (heapIndex > 0) {
        const int32_t parent = (heapIndex - 1) / 2;
        if (mNodes[mHeap[parent]].mF <= f)
            break;

        mHeap[heapIndex] = mHeap[parent];
        mNodes[mHeap[heapIndex]].mHeapIndex = heapIndex;
        heapIndex = parent;
    }
    mHeap[heapIndex] = moved;
    mNodes[moved].mHeapIndex = heapIndex;
}

// two children of equal f: the game takes the right one
void PathFinder::_siftDown(int32_t heapIndex) {
    const int32_t moved = mHeap[heapIndex];
    const float f = mNodes[moved].mF;
    const int32_t size = (int32_t) mHeap.size();
    while (true) {
        const int32_t left = heapIndex * 2 + 1;
        if (left >= size)
            break;

        const int32_t right = left + 1;
        const int32_t child = right < size && mNodes[mHeap[right]].mF <= mNodes[mHeap[left]].mF ? right : left;
        if (mNodes[mHeap[child]].mF >= f)
            break;

        mHeap[heapIndex] = mHeap[child];
        mNodes[mHeap[heapIndex]].mHeapIndex = heapIndex;
        heapIndex = child;
    }
    mHeap[heapIndex] = moved;
    mNodes[moved].mHeapIndex = heapIndex;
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
